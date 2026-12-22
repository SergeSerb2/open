#!/usr/bin/env python3
"""P0 parity scenario runner for Zen 1.26b and Open Desktop.

Usage:
  /home/serge/.cache/open-desktop/venv/bin/python Desktop/tests/e2e/runner.py \
      --backend zen --scenario all --with-negative
"""

from __future__ import annotations

import argparse
import hashlib
import json
import plistlib
import sqlite3
import sys
import time
import traceback
from pathlib import Path
from typing import Any

_E2E_DIR = Path(__file__).resolve().parent
if str(_E2E_DIR) not in sys.path:
    sys.path.insert(0, str(_E2E_DIR))

from backend_open import OpenBackend
from fixtures_server import FixtureServer
from protocol import (
    PINNED_EXTENSION,
    ProtocolError,
    ScenarioContext,
    ScenarioFailure,
    ScenarioInconclusive,
    ScenarioSkip,
)
from scenarios.p0 import P0_SCENARIOS, SCENARIOS_BY_ID, ScenarioSpec
from scenarios.p1 import P1_SCENARIOS, P1_SCENARIOS_BY_ID

_REPO_ROOT = _E2E_DIR.parents[2]
DEFAULT_REFS_FILE = _E2E_DIR / "refs" / "zen-1.26b.json"
DEFAULT_P1_REFS_FILE = _E2E_DIR / "refs" / "zen-1.26b-p1.json"
DEFAULT_LOG_ROOT = _REPO_ROOT / ".re" / "e2e"

# Maps Zen startup prefs declared on P1ScenarioSpec to their PROTOCOL.md §12.20
# neutral pref names so startup/negative-control prefs apply on Open Desktop.
_ZEN_STARTUP_PREF_MAP: dict[str, str] = {
    "zen.mediacontrols.enabled": "media.controls_enabled",
    "zen.welcome-screen.seen": "welcome.seen",
    "zen.workspaces.separate-essentials": "spaces.separate_essentials",
    "zen.integrations.enabled": "integrations.enabled",
    "zen.integrations.google-calendar.enabled": "integrations.google_calendar.enabled",
    "zen.integrations.google-calendar.prompted": "integrations.google_calendar.prompted",
}


# P0 performs these negative controls directly on Open's disposable session
# and history. They have no Chromium preference equivalent (see scenarios/p0.py).
_OPEN_SESSION_CONTROLS = {
    "P0-02": {"browser.sessionstore.max_serialize_back": 1, "zen.window-sync.sync-only-pinned-tabs": True},
    "P0-03": {"browser.startup.page": 0, "browser.sessionstore.resume_from_crash": False},
    "P0-06": {"browser.sessionstore.max_serialize_back": 0},
}


def _suite_source_hash(suite: str) -> str:
    fname = "p1.py" if suite == "p1" else "p0.py"
    path = _E2E_DIR / "scenarios" / fname
    return hashlib.sha256(path.read_bytes()).hexdigest()[:16]


def load_refs(refs_path: Path) -> dict[str, Any]:
    if not refs_path.is_file():
        return {"zen_version": "1.26b", "pinned_extension": PINNED_EXTENSION, "scenarios": {}}
    return json.loads(refs_path.read_text(encoding="utf-8"))


def save_refs(refs_path: Path, data: dict[str, Any]) -> None:
    refs_path.parent.mkdir(parents=True, exist_ok=True)
    refs_path.write_text(json.dumps(data, indent=2, sort_keys=True) + "\n", encoding="utf-8")


def run_one(
    spec: ScenarioSpec,
    *,
    backend_name: str,
    negative: bool,
    existing_refs: dict[str, Any],
    open_binary: Path | None,
    log_root: Path,
    open_headless: bool,
) -> dict[str, Any]:
    t0 = time.monotonic()
    tag = f"{spec.id}{'_neg' if negative else ''}"
    log_dir = log_root / "logs" / tag

    if spec.open_only and backend_name == "zen":
        return {
            "id": spec.id,
            "title": spec.title,
            "negative": negative,
            "status": "SKIP(open-only)",
            "step": None,
            "kind": None,
            "message": "Open-only scenario",
            "expected_neg_step": spec.neg_expected_step if negative else None,
            "neg_matched_step": None,
            "refs": {},
            "skipped_open_checks": ["entire scenario"],
            "info": {},
            "duration_s": 0.0,
        }

    not_testable = getattr(spec, "not_testable_on_zen", None)
    if not_testable and backend_name == "zen":
        return {
            "id": spec.id,
            "title": spec.title,
            "negative": negative,
            "status": "SKIP(not-testable-on-zen)",
            "step": None,
            "kind": None,
            "message": not_testable,
            "expected_neg_step": spec.neg_expected_step if negative else None,
            "neg_matched_step": None,
            "refs": {},
            "skipped_open_checks": [],
            "info": {"not_testable_on_zen": not_testable},
            "duration_s": 0.0,
        }

    fx = FixtureServer()
    ctx = ScenarioContext(
        scenario_id=spec.id,
        backend_name=backend_name,
        negative=negative,
        existing_refs=dict(existing_refs),
        fixture_port=fx.port,
        _fixture_base=fx.base_url,
    )

    backend: Any = None
    hello: dict[str, Any] | None = None
    try:
        startup_prefs = dict(getattr(spec, "startup_zen_prefs", ()))
        if negative:
            startup_prefs.update(getattr(spec, "neg_startup_zen_prefs", ()))
        if backend_name == "zen":
            from backend_zen import ZenBackend

            backend = ZenBackend(
                fixture_origin=fx.origin,
                alt_origin=fx.alt_origin,
                initial_raw_prefs=startup_prefs,
                log_dir=log_dir,
            )
        elif backend_name == "open":
            if open_binary is None:
                raise ValueError("--open-binary is required for --backend open")
            flags = ["--headless", "--screen-info={3200x2000}"] if open_headless else []
            if open_headless and sys.platform == "darwin" and spec.id == "P1-16":
                # An occluded Settings window stops producing the compositor
                # frames that input.click waits for before hit testing.
                flags.append("--disable-backgrounding-occluded-windows")
            if spec.id in ("P1-06", "P1-07"):
                flags.append("--host-resolver-rules=MAP fixture.test 127.0.0.1, MAP alt.test 127.0.0.1, "
                             "MAP a.test 127.0.0.1, MAP b.test 127.0.0.1, MAP sub.fixture.test 127.0.0.1")
            backend = OpenBackend(
                open_binary,
                extra_args=flags,
                fixture_origin=fx.origin,
                log_dir=log_dir,
            )
            if spec.id in ("P1-01", "P1-03"):
                profile = backend.profile_dir / "Default"
                profile.mkdir()
                (profile / "Preferences").write_text(json.dumps({
                    "download": {"default_directory": str(profile / "Downloads")},
                }), encoding="utf-8")
            if spec.id == "P1-15":
                # Discovery runs before app.ready. Use the same on-disk layout
                # as Chrome, in the disposable browser data directory.
                for name in ("Default", "Work"):
                    directory = backend.profile_dir / "Chrome" / name
                    directory.mkdir(parents=True)
                    (directory / "Bookmarks").write_text(json.dumps({"roots": {
                        "bookmark_bar": {"name": "Reading", "type": "folder", "children": [
                            {"type": "url", "name": name, "url": fx.url(f"p/import-{name}")},
                        ]},
                    }}), encoding="utf-8")
                broken = backend.profile_dir / "Firefox" / "Incomplete"
                broken.mkdir(parents=True)
                with sqlite3.connect(broken / "places.sqlite") as db:
                    db.execute("CREATE TABLE moz_bookmarks(id INTEGER PRIMARY KEY)")
                if sys.platform == "darwin":
                    safari = backend.profile_dir / "Safari"
                    safari.mkdir()
                    (safari / "Bookmarks.plist").write_bytes(plistlib.dumps({"Children": [
                        {"URLString": fx.url("p/broken"), "URIDictionary": {"title": 42}},
                    ]}))
            # Onboarding and media observers can already have run by hello.
            if negative and spec.id in _OPEN_SESSION_CONTROLS:
                if startup_prefs != _OPEN_SESSION_CONTROLS[spec.id]:
                    raise ValueError(f"Unmapped session control for {spec.id}: {startup_prefs}")
                ctx.info["open_session_control"] = startup_prefs
            elif startup_prefs:
                prefs: dict[str, Any] = {}
                for key, value in startup_prefs.items():
                    if key not in _ZEN_STARTUP_PREF_MAP:
                        raise ValueError(f"Unmapped startup preference for Open: {key}")
                    target = prefs
                    *path, leaf = _ZEN_STARTUP_PREF_MAP[key].split(".")
                    for part in path:
                        target = target.setdefault(part, {})
                    target[leaf] = value
                profile = backend.profile_dir / "Default"
                profile.mkdir()
                (profile / "Preferences").write_text(json.dumps({"open": prefs}), encoding="utf-8")
        else:
            raise ValueError(f"Unknown backend: {backend_name!r}")

        hello = backend.launch()
        spec.fn(backend, fx, ctx)

        status = "PASS"
        step = None
        kind = None
        message = ""
    except ScenarioSkip as sk:
        status = "SKIP(open-only)"
        step = ctx.current_step
        kind = "skip"
        message = sk.reason
    except ScenarioFailure as sf:
        status = "FAIL"
        step = sf.step
        kind = sf.kind
        message = sf.message
    except ScenarioInconclusive as si:
        status = "INCONCLUSIVE"
        step = si.step
        kind = "inconclusive"
        message = si.message
    except ProtocolError as pe:
        if pe.code in ("not_implemented", "rejected"):
            status = "FAIL"
            kind = pe.code
        else:
            status = "ERROR"
            kind = pe.code
        step = ctx.current_step
        message = str(pe)
    except Exception as exc:
        status = "ERROR"
        step = ctx.current_step
        kind = type(exc).__name__
        message = f"{exc}\n{traceback.format_exc()}"
    finally:
        if backend is not None:
            try:
                backend.close()
            except Exception:
                pass
        fx.close()

    neg_matched = None
    if negative:
        neg_matched = status == "FAIL" and step == spec.neg_expected_step

    return {
        "id": spec.id,
        "title": spec.title,
        "negative": negative,
        "status": status,
        "step": step,
        "kind": kind,
        "message": message.splitlines()[0] if message else "",
        "full_message": message,
        "expected_neg_step": spec.neg_expected_step if negative else None,
        "neg_matched_step": neg_matched,
        "hello": hello,
        "refs": ctx.recorded_refs,
        "skipped_open_checks": ctx.skipped_open_checks,
        "info": ctx.info,
        "duration_s": round(time.monotonic() - t0, 2),
    }


def render_markdown_table(
    normal_results: dict[str, dict[str, Any]],
    neg_results: dict[str, dict[str, Any]],
    backend_name: str,
    suite_scenarios: list[Any] | None = None,
) -> str:
    lines = [
        f"| Scenario | Title | {backend_name.title()} Result | Neg Control (declared step) | Recorded [ref] keys |",
        "| --- | --- | --- | --- | --- |",
    ]
    for spec in (suite_scenarios if suite_scenarios is not None else P0_SCENARIOS):
        sid = spec.id
        if sid not in normal_results and sid not in neg_results:
            continue
        nr = normal_results.get(sid)
        ng = neg_results.get(sid)

        if nr is None:
            z_col = "-"
            ref_col = "-"
        elif nr["status"] == "PASS":
            z_col = f"PASS ({nr['duration_s']}s)"
            ref_col = ", ".join(sorted(nr["refs"].keys())) or "(none)"
        elif nr["status"].startswith("SKIP"):
            z_col = nr["status"]
            ref_col = "N/A"
        else:
            z_col = f"{nr['status']} @ `{nr['step']}`: {nr['message'][:80]}"
            ref_col = ", ".join(sorted(nr["refs"].keys())) or "(none)"

        if nr and (upstream_steps := nr["info"].get("KNOWN-UPSTREAM")):
            steps = ", ".join(f"`{step}`" for step in upstream_steps)
            z_col += f", KNOWN-UPSTREAM shortcut at {steps}"

        if ng is None:
            n_col = "-"
        elif ng["status"].startswith("SKIP"):
            n_col = ng["status"]
        elif ng["neg_matched_step"]:
            n_col = f"YES (FAIL @ `{ng['step']}`)"
        else:
            n_col = f"NO ({ng['status']} @ `{ng['step']}`, expected `{ng['expected_neg_step']}`)"

        lines.append(f"| {sid} | {spec.title} | {z_col} | {n_col} | {ref_col} |")
    return "\n".join(lines) + "\n"


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--backend", choices=["zen", "open"], default="zen")
    parser.add_argument(
        "--suite",
        choices=["p0", "p1"],
        default="p0",
        help="Scenario suite to run ('p0' default; 'p1' for M4 full-parity scenarios)",
    )
    parser.add_argument(
        "--scenario",
        default="all",
        help="Comma-separated scenario IDs (e.g. P0-01,P0-02 or P1-01) or 'all'",
    )
    parser.add_argument("--lane", choices=["all", "loopback", "network"], default="all")
    parser.add_argument("--negative", action="store_true", help="Run only negative control(s)")
    parser.add_argument(
        "--with-negative",
        action="store_true",
        help="Run normal scenario first, then its negative control",
    )
    parser.add_argument("--open-headless", action="store_true", help="Run Open without a display")
    parser.add_argument("--open-binary", type=Path, default=None)
    parser.add_argument("--refs-file", type=Path, default=None)
    parser.add_argument("--out-dir", type=Path, default=DEFAULT_LOG_ROOT)
    args = parser.parse_args(argv)

    suite_scenarios: list[Any] = list(P1_SCENARIOS) if args.suite == "p1" else list(P0_SCENARIOS)
    all_by_id: dict[str, Any] = {**SCENARIOS_BY_ID, **P1_SCENARIOS_BY_ID}
    if args.refs_file is None:
        args.refs_file = DEFAULT_P1_REFS_FILE if args.suite == "p1" else DEFAULT_REFS_FILE

    if args.scenario == "all":
        selected = list(suite_scenarios)
    else:
        ids = [s.strip() for s in args.scenario.split(",") if s.strip()]
        selected = []
        for sid in ids:
            if sid not in all_by_id:
                parser.error(f"Unknown scenario ID: {sid!r}")
            selected.append(all_by_id[sid])

    if args.lane != "all":
        selected = [s for s in selected if s.lane == args.lane]

    refs_doc = load_refs(args.refs_file)
    refs_doc["scenario_source_hash"] = _suite_source_hash(args.suite)
    refs_doc["pinned_extension"] = PINNED_EXTENSION

    normal_results: dict[str, dict[str, Any]] = {}
    neg_results: dict[str, dict[str, Any]] = {}

    args.out_dir.mkdir(parents=True, exist_ok=True)
    results_json = args.out_dir / "results.json"
    results_md = args.out_dir / "results.md"

    def _flush_results() -> str:
        payload = {
            "backend": args.backend,
            "suite": args.suite,
            "timestamp": time.strftime("%Y-%m-%dT%H:%M:%S%z"),
            "normal": normal_results,
            "negative": neg_results,
        }
        results_json.write_text(json.dumps(payload, indent=2) + "\n", encoding="utf-8")
        md_table = render_markdown_table(normal_results, neg_results, args.backend, suite_scenarios=selected)
        results_md.write_text(md_table, encoding="utf-8")
        return md_table

    for spec in selected:
        if not args.negative:
            print(f"=== Running {spec.id}: {spec.title} ({args.backend}) ===", flush=True)
            existing = refs_doc["scenarios"].get(spec.id, {}).get("refs", {})
            res = run_one(
                spec,
                backend_name=args.backend,
                negative=False,
                existing_refs=existing,
                open_binary=args.open_binary,
                open_headless=args.open_headless,
                log_root=args.out_dir,
            )
            normal_results[spec.id] = res
            print(
                f"  -> {res['status']}"
                + (f" @ {res['step']}: {res['message']}" if res["step"] else "")
                + f" ({res['duration_s']}s)",
                flush=True,
            )
            if args.backend == "zen" and res["status"] == "PASS":
                refs_doc["hello"] = res.get("hello")
                refs_doc["scenarios"][spec.id] = {
                    "title": spec.title,
                    "refs": res["refs"],
                    "info": res["info"],
                    "skipped_open_checks": res["skipped_open_checks"],
                }
                save_refs(args.refs_file, refs_doc)
            _flush_results()

        if args.negative or args.with_negative:
            print(f"=== Running {spec.id} NEGATIVE ({args.backend}) ===", flush=True)
            existing = refs_doc["scenarios"].get(spec.id, {}).get("refs", {})
            nres = run_one(
                spec,
                backend_name=args.backend,
                negative=True,
                existing_refs=existing,
                open_binary=args.open_binary,
                open_headless=args.open_headless,
                log_root=args.out_dir,
            )
            neg_results[spec.id] = nres
            print(
                f"  -> {nres['status']} @ {nres['step']} (expected {nres['expected_neg_step']}, "
                f"matched={nres['neg_matched_step']}) [{nres['message']}] ({nres['duration_s']}s)",
                flush=True,
            )
            _flush_results()

    md_table = _flush_results()
    print("\n" + md_table, flush=True)
    print(f"Wrote {results_json} and {results_md}", flush=True)

    any_bad = any(
        r["status"] not in ("PASS", "SKIP(open-only)", "SKIP(not-testable-on-zen)")
        for r in normal_results.values()
    ) or any(
        (not r["status"].startswith("SKIP")) and (not r["neg_matched_step"])
        for r in neg_results.values()
    )
    return 1 if any_bad else 0


if __name__ == "__main__":
    sys.exit(main())
