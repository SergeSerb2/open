#!/usr/bin/env python3
"""Render Lift-styled benchmark comparison cards (SVG + 2x PNG) from a run directory.

Reads colors exclusively from Desktop/webui/sidebar/tokens.css, reuses summary.py's
matched-round VALID filtering and median/IQR math, and refuses non-publishable runs
unless --draft is explicitly passed.
"""
from __future__ import annotations

import argparse
import collections
import ctypes
import ctypes.util
import dataclasses
import datetime as dt
import html
import json
import math
from pathlib import Path
import re
import shutil
import subprocess
import sys

HERE = Path(__file__).resolve().parent
if str(HERE) not in sys.path:
    sys.path.insert(0, str(HERE))

import summary

REPO_ROOT = HERE.parents[2]
DEFAULT_TOKENS = REPO_ROOT / "Desktop/webui/sidebar/tokens.css"
DEFAULT_MARK = REPO_ROOT / "brand/lift/mark/one-color-small.svg"

MIN_MATCHED_ROUNDS = 5
PUBLISHABLE = "PUBLISHABLE"
DRAFT_BANNER_TEXT = "DRAFT — NOT FOR PUBLICATION"

WIDTH = 1600
BASE_HEIGHT = 1000
DRAFT_BANNER_HEIGHT = 64

FONT_SANS = "'Instrument Sans', -apple-system, BlinkMacSystemFont, 'Liberation Sans', 'DejaVu Sans', sans-serif"

DISPLAY_NAMES = {
    "open": "Open",
    "chrome": "Chrome",
    "zen": "Zen",
    "helium": "Helium",
    "brave": "Brave",
    "vivaldi": "Vivaldi",
    "floorp": "Floorp",
    "ardia": "Ardia",
    "aside": "Aside",
    "dia": "Dia",
    "orion": "Orion",
}


@dataclasses.dataclass(frozen=True)
class MetricSpec:
    metric: str
    field: str
    title: str
    subtitle: str
    unit: str
    scale: float
    lower_is_better: bool
    decimals: int | None  # None = adaptive


@dataclasses.dataclass(frozen=True)
class CardSpec:
    name: str
    title: str
    subtitle: str
    metrics: tuple[MetricSpec, ...]


CARDS: dict[str, CardSpec] = {
    "startup": CardSpec(
        name="startup",
        title="Startup Time",
        subtitle="Time to first visible painted window (visible_paint_ms) · Lower is better",
        metrics=(
            MetricSpec(
                metric="cold",
                field="visible_paint_ms",
                title="Cold Start",
                subtitle="Fresh profile · Lower is better",
                unit="ms",
                scale=1.0,
                lower_is_better=True,
                decimals=None,
            ),
            MetricSpec(
                metric="warm",
                field="visible_paint_ms",
                title="Warm Start",
                subtitle="Primed profile · Lower is better",
                unit="ms",
                scale=1.0,
                lower_is_better=True,
                decimals=None,
            ),
        ),
    ),
    "memory": CardSpec(
        name="memory",
        title="Memory Footprint",
        subtitle="Total resource-coalition physical memory after 60 s idle · Lower is better",
        metrics=(
            MetricSpec(
                metric="memory1",
                field="footprint_bytes",
                title="1 Tab",
                subtitle="60 s idle · Lower is better",
                unit="MiB",
                scale=1.0 / (1024 * 1024),
                lower_is_better=True,
                decimals=0,
            ),
            MetricSpec(
                metric="memory10",
                field="footprint_bytes",
                title="10 Tabs",
                subtitle="60 s idle · Lower is better",
                unit="MiB",
                scale=1.0 / (1024 * 1024),
                lower_is_better=True,
                decimals=0,
            ),
            MetricSpec(
                metric="memory30",
                field="footprint_bytes",
                title="30 Tabs",
                subtitle="60 s idle · Lower is better",
                unit="MiB",
                scale=1.0 / (1024 * 1024),
                lower_is_better=True,
                decimals=0,
            ),
        ),
    ),
    "efficiency": CardSpec(
        name="efficiency",
        title="Responsiveness, CPU, Area & Disk",
        subtitle="Navigation latency, 60 s idle CPU (11 tabs), hidden-sidebar viewport area, and bundle size",
        metrics=(
            MetricSpec(
                metric="navigation",
                field="navigation_ms",
                title="Navigation Latency",
                subtitle="Same-origin paint · Lower is better",
                unit="ms",
                scale=1.0,
                lower_is_better=True,
                decimals=1,
            ),
            MetricSpec(
                metric="cpu",
                field="cpu_s",
                title="Idle CPU (11 Tabs)",
                subtitle="Coalition CPU over 60 s · Lower is better",
                unit="s",
                scale=1.0,
                lower_is_better=True,
                decimals=2,
            ),
            MetricSpec(
                metric="hidden",
                field="page_px2",
                title="Hidden-Sidebar Area",
                subtitle="Compact inner viewport · Higher is better",
                unit="Mpx",
                scale=1.0 / 1_000_000.0,
                lower_is_better=False,
                decimals=2,
            ),
            MetricSpec(
                metric="disk",
                field="allocated_bytes",
                title="Disk Footprint",
                subtitle="Allocated app bundle · Lower is better",
                unit="MiB",
                scale=1.0 / (1024 * 1024),
                lower_is_better=True,
                decimals=0,
            ),
        ),
    ),
    "benchmarks": CardSpec(
        name="benchmarks",
        title="Web Benchmarks",
        subtitle="Unmodified WebKit suites served over loopback · Higher is better",
        metrics=(
            MetricSpec(
                metric="speedometer",
                field="score",
                title="Speedometer 3.1",
                subtitle="Higher is better",
                unit="",
                scale=1.0,
                lower_is_better=False,
                decimals=1,
            ),
            MetricSpec(
                metric="jetstream",
                field="score",
                title="JetStream 3.0",
                subtitle="Higher is better",
                unit="",
                scale=1.0,
                lower_is_better=False,
                decimals=1,
            ),
            MetricSpec(
                metric="motionmark",
                field="score",
                title="MotionMark 1.3.1",
                subtitle="Higher is better",
                unit="",
                scale=1.0,
                lower_is_better=False,
                decimals=None,
            ),
        ),
    ),
}
CARD_ORDER = ("startup", "memory", "efficiency", "benchmarks")


@dataclasses.dataclass(frozen=True)
class Tokens:
    ground: str
    sail: str
    ink: str
    sky: str
    on_sky: str
    flame: str
    sun: str
    on_sun: str
    text: str
    text_quiet: str
    hover_bg: str
    element_bg: str
    line: str
    separator: str
    separator_alpha: float
    fold: str
    fold_alpha: float
    lifted_border: str
    lifted_shadow: str
    bar_other: str
    bar_other_on_sail: str
    row_open_bg: str
    weave_opacity: float


def _unhex(h: str) -> tuple[int, int, int]:
    return int(h[1:3], 16), int(h[3:5], 16), int(h[5:7], 16)


def _tohex(rgb: tuple[float, float, float]) -> str:
    return "#" + "".join(f"{round(max(0.0, min(255.0, v))):02x}" for v in rgb)


def _mix_hex(bg: str, fg: str, alpha: float) -> str:
    b, f = _unhex(bg), _unhex(fg)
    return _tohex(tuple(bv + (fv - bv) * alpha for bv, fv in zip(b, f)))


def _require_match(pattern: str, text: str, label: str) -> re.Match[str]:
    m = re.search(pattern, text, re.S)
    if not m:
        raise ValueError(f"Missing Lift token {label} in tokens.css")
    return m


def load_tokens(path: Path) -> Tokens:
    """Parse exact Light-mode Lift tokens from Desktop/webui/sidebar/tokens.css."""
    raw = path.read_text(encoding="utf-8")
    css = re.sub(r"#([0-9a-fA-F])([0-9a-fA-F])([0-9a-fA-F])\b", r"#\1\1\2\2\3\3", raw)

    def light_dark_hex(prop: str) -> str:
        m = _require_match(rf"--open-{prop}:\s*light-dark\((#[0-9a-fA-F]{{6}}),\s*(#[0-9a-fA-F]{{6}})\)", css, prop)
        return m.group(1).lower()

    def plain_hex(prop: str) -> str:
        m = _require_match(rf"--open-{prop}:\s*(#[0-9a-fA-F]{{6}})", css, prop)
        return m.group(1).lower()

    def ink_mix_pct(prop: str, light_dark: bool = False) -> float:
        if light_dark:
            m = _require_match(
                rf"--open-{prop}:\s*light-dark\(color-mix\(in srgb,\s*var\(--open-ink\)\s*(\d+)%",
                css,
                prop,
            )
        else:
            m = _require_match(
                rf"--open-{prop}:\s*color-mix\(in srgb,\s*var\(--open-ink\)\s*(\d+)%",
                css,
                prop,
            )
        return int(m.group(1)) / 100.0

    def light_rgb_alpha(prop: str) -> tuple[str, float]:
        m = _require_match(
            rf"--open-{prop}:\s*light-dark\(rgb\((\d+)\s+(\d+)\s+(\d+)\s*/\s*([0-9.]+)\)",
            css,
            prop,
        )
        color = _tohex((int(m.group(1)), int(m.group(2)), int(m.group(3))))
        return color, float(m.group(4))

    ground = light_dark_hex("window-bg")
    sail = light_dark_hex("sail")
    ink = light_dark_hex("ink")
    sky = light_dark_hex("sky")
    on_sky = light_dark_hex("on-sky")
    flame = light_dark_hex("flame")
    sun = plain_hex("sun")
    on_sun = plain_hex("on-sun")

    text_alpha = ink_mix_pct("text")
    quiet_alpha = ink_mix_pct("text-quiet")
    hover_alpha = ink_mix_pct("hover-bg", light_dark=True)
    elem_alpha = ink_mix_pct("element-bg", light_dark=True)
    line_alpha = ink_mix_pct("line")

    sep_hex, sep_alpha = light_rgb_alpha("separator")
    fold_hex, fold_alpha = light_rgb_alpha("fold")

    lifted_m = _require_match(
        r"--open-lifted-shadow:.*?0 0 0 0\.5px light-dark\(rgb\((\d+)\s+(\d+)\s+(\d+)\s*/\s*([0-9.]+)\).*?"
        r"0 6px 20px light-dark\(rgb\((\d+)\s+(\d+)\s+(\d+)\s*/\s*([0-9.]+)\)",
        css,
        "lifted-shadow",
    )
    lifted_border_alpha = float(lifted_m.group(4))
    lifted_shadow_rgb = (int(lifted_m.group(5)), int(lifted_m.group(6)), int(lifted_m.group(7)))
    lifted_shadow_alpha = float(lifted_m.group(8))

    weave_m = _require_match(r"--open-weave:.*?fill-opacity='([0-9.]+)'", css, "weave")
    weave_opacity = float(weave_m.group(1))

    return Tokens(
        ground=ground,
        sail=sail,
        ink=ink,
        sky=sky,
        on_sky=on_sky,
        flame=flame,
        sun=sun,
        on_sun=on_sun,
        text=_mix_hex(sail, ink, text_alpha),
        text_quiet=_mix_hex(sail, ink, quiet_alpha),
        hover_bg=_mix_hex(sail, ink, hover_alpha),
        element_bg=_mix_hex(sail, ink, elem_alpha),
        line=_mix_hex(sail, ink, line_alpha),
        separator=sep_hex,
        separator_alpha=sep_alpha,
        fold=fold_hex,
        fold_alpha=fold_alpha,
        lifted_border=_mix_hex(ground, ink, lifted_border_alpha),
        lifted_shadow=f"rgba({lifted_shadow_rgb[0]},{lifted_shadow_rgb[1]},{lifted_shadow_rgb[2]},{lifted_shadow_alpha})",
        bar_other=_mix_hex(sail, sep_hex, sep_alpha),
        bar_other_on_sail=_mix_hex(sail, sep_hex, sep_alpha),
        row_open_bg=_mix_hex(sail, ink, elem_alpha),
        weave_opacity=weave_opacity,
    )


def load_mark_paths(path: Path) -> str:
    """Extract vector paths from Open's own Twist one-color-small.svg mark."""
    text = path.read_text(encoding="utf-8")
    m = re.search(r"<g[^>]*>(.*)</g>", text, re.S)
    if not m:
        raise ValueError(f"Unexpected mark SVG structure in {path}")
    return m.group(1).strip()


@dataclasses.dataclass
class BrowserRow:
    browser: str
    display_name: str
    version: str
    build: str
    median: float
    iqr: float
    lo: float
    hi: float
    n: int


@dataclasses.dataclass
class MetricSummary:
    metric: str
    rounds_planned: int
    matched_rounds: int
    excluded_rounds: list[int]
    publications: set[str | None]
    browsers_planned: list[str]
    rows_by_field: dict[str, list[BrowserRow]]
    model: str
    macOS: str
    os_build: str
    power: str
    os_display: tuple[float, ...]
    refresh_suffix: str
    timestamps: list[float]
    open_version: str | None
    open_build: str | None
    open_app: str | None
    control_outcomes: dict[str, dict[str, object]]


def load_metric_dir(folder: Path) -> MetricSummary | None:
    """Load one metric directory using summary.py's exact VALID/matched-round rules."""
    plan_path = folder / "plan.json"
    if not plan_path.exists():
        return None
    plan = json.loads(plan_path.read_text(encoding="utf-8"))
    jobs = plan["jobs"]
    if not jobs:
        raise ValueError(f"Empty plan in {plan_path}")
    metric = jobs[0]["metric"]
    rows: dict[tuple[str, str], list[dict]] = collections.defaultdict(list)
    missing: collections.Counter[tuple[str, str]] = collections.Counter()
    excluded: set[int] = set()
    publications: set[str | None] = set()
    browsers_planned: list[str] = []

    for index, job in enumerate(jobs):
        if job["browser"] not in browsers_planned:
            browsers_planned.append(job["browser"])
        publications.add(job.get("publication"))
        sample_file = folder / f"sample-{index:04}.json"
        key = (job["browser"], job["arm"])
        if not sample_file.exists():
            missing[key] += 1
            excluded.add(job["round"])
            continue
        record = json.loads(sample_file.read_text(encoding="utf-8"))
        if any(record.get(k) != v for k, v in job.items()):
            raise ValueError(f"Schedule mismatch {sample_file}")
        publications.add(record.get("publication"))
        rows[key].append(record)
        if record["status"] != "VALID" or record["invalid"]:
            excluded.add(job["round"])

    all_rows = [r for group in rows.values() for r in group]
    if not all_rows:
        return None

    kept = [r for r in all_rows if r["round"] not in excluded]
    if not kept:
        return MetricSummary(
            metric=metric,
            rounds_planned=plan["rounds"],
            matched_rounds=0,
            excluded_rounds=sorted(excluded),
            publications=publications,
            browsers_planned=browsers_planned,
            rows_by_field={},
            model=all_rows[0]["model"],
            macOS=all_rows[0]["macOS"],
            os_build=all_rows[0]["os_build"],
            power=all_rows[0]["before"]["power"],
            os_display=tuple(all_rows[0].get("os_display", all_rows[0].get("display", []))),
            refresh_suffix="",
            timestamps=[r["before"]["at"] for r in all_rows if "at" in r.get("before", {})],
            open_version=None,
            open_build=None,
            open_app=None,
            control_outcomes={},
        )

    # Exact condition & version invariants from summary.py
    conditions = {
        (
            r["model"],
            r["os_build"],
            r["before"]["power"],
            r.get("commit"),
            tuple(r.get("os_display", r.get("display", []))),
            r.get("displayed_score", "").partition("@")[2],
        )
        for r in kept
    }
    if len(conditions) > 1:
        raise ValueError(f"{metric}: Incompatible machine, power or suite conditions")

    for browser in {r["browser"] for r in kept}:
        versions = {(r["app"], r["version"], r["build"]) for r in kept if r["browser"] == browser}
        if len(versions) != 1:
            raise ValueError(f"{metric}: Different versions of {browser}")

    matched_rounds = plan["rounds"] - len(excluded)
    rows_by_field: dict[str, list[BrowserRow]] = collections.defaultdict(list)
    control_arms: dict[str, dict[str, tuple[float, float]]] = collections.defaultdict(dict)

    for key in sorted(set(rows) | set(missing)):
        browser, arm = key
        group = rows[key]
        valid = [r for r in group if r["round"] not in excluded]
        if not valid:
            continue
        version = valid[0]["version"]
        build = valid[0]["build"]
        for field in valid[0]["values"]:
            vals = [float(r["values"][field]) for r in valid]
            if len(vals) >= 2:
                med, spread = summary.stats(vals)
            else:
                med, spread = vals[0], 0.0
            if arm == "main":
                rows_by_field[field].append(
                    BrowserRow(
                        browser=browser,
                        display_name=DISPLAY_NAMES.get(browser, browser.capitalize()),
                        version=version,
                        build=build,
                        median=med,
                        iqr=spread,
                        lo=min(vals),
                        hi=max(vals),
                        n=len(vals),
                    )
                )
            else:
                control_arms[browser][arm] = (med, spread)

    control_outcomes: dict[str, dict[str, object]] = {}
    if control_arms and matched_rounds >= 2:
        for browser, arms in control_arms.items():
            if {"A", "B", "delay"}.issubset(arms):
                control_outcomes[browser] = summary.controls(arms)

    first = kept[0]
    open_samples = [r for r in kept if r["browser"] == "open"]
    refresh_suffix = first.get("displayed_score", "").partition("@")[2].strip()
    return MetricSummary(
        metric=metric,
        rounds_planned=plan["rounds"],
        matched_rounds=matched_rounds,
        excluded_rounds=sorted(excluded),
        publications=publications,
        browsers_planned=browsers_planned,
        rows_by_field=dict(rows_by_field),
        model=first["model"],
        macOS=first["macOS"],
        os_build=first["os_build"],
        power=first["before"]["power"],
        os_display=tuple(first.get("os_display", first.get("display", []))),
        refresh_suffix=refresh_suffix,
        timestamps=[float(r["before"]["at"]) for r in kept if "at" in r.get("before", {})],
        open_version=open_samples[0]["version"] if open_samples else None,
        open_build=open_samples[0]["build"] if open_samples else None,
        open_app=open_samples[0]["app"] if open_samples else None,
        control_outcomes=control_outcomes,
    )


def discover_metrics(run_dir: Path) -> dict[str, MetricSummary]:
    """Load all metric directories under a night run root or a single metric directory."""
    if not run_dir.is_dir():
        raise ValueError(f"Run directory does not exist: {run_dir}")
    loaded: dict[str, MetricSummary] = {}
    if (run_dir / "plan.json").exists():
        ms = load_metric_dir(run_dir)
        if ms is not None:
            loaded[ms.metric] = ms
        return loaded
    for child in sorted(run_dir.iterdir()):
        if child.is_dir() and (child / "plan.json").exists():
            ms = load_metric_dir(child)
            if ms is not None:
                loaded[ms.metric] = ms
    return loaded


def check_publication_guard(
    run_dir: Path,
    metrics: dict[str, MetricSummary],
    card_names: list[str],
) -> list[str]:
    """Return every reason this run cannot be published. Empty list means publishable."""
    reasons: list[str] = []

    status_path = run_dir / "status.json"
    if status_path.exists():
        status = json.loads(status_path.read_text(encoding="utf-8"))
        pub = status.get("publication")
        if pub != PUBLISHABLE:
            reasons.append(f"status.json publication is {pub!r} (requires {PUBLISHABLE!r})")

    night_path = run_dir / "night.json"
    if night_path.exists():
        night = json.loads(night_path.read_text(encoding="utf-8"))
        if "publication" in night and night["publication"] != PUBLISHABLE:
            reasons.append(f"night.json publication is {night['publication']!r} (requires {PUBLISHABLE!r})")

    # Control calibration must exist and pass for any publishable comparison.
    ctrl = metrics.get("control")
    if ctrl is None:
        reasons.append("missing required control calibration directory")
    else:
        bad_pubs = sorted(str(p) for p in ctrl.publications if p != PUBLISHABLE)
        if bad_pubs:
            reasons.append(f"control has non-publishable status: {', '.join(bad_pubs)}")
        if ctrl.matched_rounds < MIN_MATCHED_ROUNDS:
            reasons.append(f"control has {ctrl.matched_rounds} matched valid rounds (need >= {MIN_MATCHED_ROUNDS})")
        if not ctrl.control_outcomes:
            reasons.append("control has no complete A/B/delay outcomes")
        for browser, outcome in ctrl.control_outcomes.items():
            if not (outcome["repeat_ok"] and outcome["delay_ok"]):
                reasons.append(f"control failed for {browser}: {outcome}")

    required_metrics: list[MetricSpec] = [
        spec for name in card_names for spec in CARDS[name].metrics
    ]
    checked_env: set[tuple[str, str, str, str, tuple[float, ...]]] = set()
    checked_open: set[tuple[str | None, str | None, str | None]] = set()

    for spec in required_metrics:
        ms = metrics.get(spec.metric)
        if ms is None:
            reasons.append(f"missing metric directory: {spec.metric}")
            continue
        bad_pubs = sorted(str(p) for p in ms.publications if p != PUBLISHABLE)
        if bad_pubs:
            reasons.append(f"{spec.metric}: publication is {', '.join(bad_pubs)} (requires {PUBLISHABLE})")
        if ms.matched_rounds < MIN_MATCHED_ROUNDS:
            reasons.append(
                f"{spec.metric}: only {ms.matched_rounds} matched valid rounds (need >= {MIN_MATCHED_ROUNDS})"
            )
        rows = ms.rows_by_field.get(spec.field, [])
        if not rows:
            reasons.append(f"{spec.metric}: missing field {spec.field!r}")
            continue
        present = {r.browser for r in rows}
        for browser in ms.browsers_planned:
            if browser not in present:
                reasons.append(f"{spec.metric}: missing valid samples for {browser}")
        for r in rows:
            if r.n < MIN_MATCHED_ROUNDS:
                reasons.append(f"{spec.metric}/{r.browser}: n={r.n} < {MIN_MATCHED_ROUNDS}")
        if "open" not in present:
            reasons.append(f"{spec.metric}: missing Open browser samples")
        checked_env.add((ms.model, ms.macOS, ms.os_build, ms.power, ms.os_display))
        if ms.open_app is not None:
            checked_open.add((ms.open_app, ms.open_version, ms.open_build))

    if len(checked_env) > 1:
        reasons.append("inconsistent machine, macOS, power, or display across metrics")
    if len(checked_open) > 1:
        reasons.append("inconsistent Open build across metrics")

    return reasons


def nice_axis(max_val: float, target_ticks: int = 4) -> tuple[float, list[float]]:
    """Compute a zero-based axis upper bound and clean evenly spaced tick values."""
    if max_val <= 0:
        return 1.0, [0.0, 0.5, 1.0]
    padded = max_val * 1.06
    raw_step = padded / target_ticks
    mag = 10.0 ** math.floor(math.log10(raw_step))
    norm = raw_step / mag
    for nice in (1.0, 1.5, 2.0, 2.5, 3.0, 4.0, 5.0, 6.0, 8.0, 10.0):
        if nice >= norm - 1e-12:
            step = nice * mag
            break
    else:
        step = 10.0 * mag
    count = math.ceil(padded / step - 1e-12)
    if count < 2:
        count = 2
    axis_max = step * count
    ticks = [round(step * i, 10) for i in range(count + 1)]
    return axis_max, ticks


def fmt_number(val: float, decimals: int | None) -> str:
    if decimals is None:
        if val >= 1000:
            return f"{val:,.0f}"
        if val >= 100:
            return f"{val:.0f}"
        return f"{val:.1f}"
    if decimals == 0:
        return f"{val:,.0f}"
    return f"{val:,.{decimals}f}"


def fmt_value(val: float, spec: MetricSpec) -> str:
    num = fmt_number(val, spec.decimals)
    return f"{num} {spec.unit}" if spec.unit else num


def fmt_tick(val: float) -> str:
    if abs(val) < 1e-9:
        return "0"
    if abs(val - round(val)) < 1e-6:
        return f"{round(val):,}"
    if abs(val * 10 - round(val * 10)) < 1e-5:
        return f"{val:,.1f}"
    return f"{val:,.2f}"


def fmt_dates(timestamps: list[float]) -> str:
    if not timestamps:
        return "unknown date"
    dates = sorted({dt.datetime.fromtimestamp(ts, tz=dt.timezone.utc).strftime("%Y-%m-%d") for ts in timestamps})
    if len(dates) == 1:
        return dates[0]
    return f"{dates[0]}–{dates[-1]}"


def fmt_display(disp: tuple[float, ...]) -> str:
    if len(disp) >= 4:
        w, h, scale, hz = disp[0], disp[1], disp[2], disp[3]
        s_txt = f"{int(scale)}x" if abs(scale - round(scale)) < 1e-3 else f"{scale:g}x"
        hz_txt = f"{int(round(hz))} Hz" if hz else ""
        parts = [f"{int(round(w))}×{int(round(h))} @{s_txt}"]
        if hz_txt:
            parts.append(hz_txt)
        return " ".join(parts)
    if len(disp) >= 2:
        return f"{int(round(disp[0]))}×{int(round(disp[1]))}"
    return ""


def _esc(text: str) -> str:
    return html.escape(text, quote=True)


def _rounded_right_bar_path(x: float, y: float, w: float, h: float, r: float) -> str:
    """Horizontal bar with sharp zero-axis left edge and rounded right corners."""
    if w <= 0:
        return ""
    rr = min(r, h / 2.0, w / 2.0)
    x1 = x + w
    y1 = y + h
    return (
        f"M {x:.2f} {y:.2f} "
        f"L {x1 - rr:.2f} {y:.2f} "
        f"A {rr:.2f} {rr:.2f} 0 0 1 {x1:.2f} {y + rr:.2f} "
        f"L {x1:.2f} {y1 - rr:.2f} "
        f"A {rr:.2f} {rr:.2f} 0 0 1 {x1 - rr:.2f} {y1:.2f} "
        f"L {x:.2f} {y1:.2f} Z"
    )


def _panel_boxes(count: int, x0: float, y0: float, w: float, h: float) -> list[tuple[float, float, float, float, bool]]:
    """Return (x, y, pw, ph, compact_rows) rectangles for 1..4 panels."""
    if count == 1:
        return [(x0, y0, w, h, False)]
    if count == 2:
        gap = 28.0
        pw = (w - gap) / 2.0
        return [
            (x0, y0, pw, h, False),
            (x0 + pw + gap, y0, pw, h, False),
        ]
    if count == 3:
        gap = 24.0
        pw = (w - 2 * gap) / 3.0
        return [
            (x0 + i * (pw + gap), y0, pw, h, False)
            for i in range(3)
        ]
    if count == 4:
        gx, gy = 24.0, 20.0
        pw = (w - gx) / 2.0
        ph = (h - gy) / 2.0
        return [
            (x0, y0, pw, ph, True),
            (x0 + pw + gx, y0, pw, ph, True),
            (x0, y0 + ph + gy, pw, ph, True),
            (x0 + pw + gx, y0 + ph + gy, pw, ph, True),
        ]
    raise ValueError(f"Unsupported panel count: {count}")


def render_panel(
    spec: MetricSpec,
    ms: MetricSummary,
    box: tuple[float, float, float, float, bool],
    tokens: Tokens,
    panel_idx: int,
) -> str:
    px, py, pw, ph, compact = box
    raw_rows = ms.rows_by_field[spec.field]
    # Sort best-to-worst honestly; break ties deterministically by display name (never biasing Open).
    if spec.lower_is_better:
        rows = sorted(raw_rows, key=lambda r: (round(r.median, 9), r.display_name.lower()))
    else:
        rows = sorted(raw_rows, key=lambda r: (-round(r.median, 9), r.display_name.lower()))

    scaled = [
        (r, r.median * spec.scale, r.lo * spec.scale, r.hi * spec.scale)
        for r in rows
    ]
    max_hi = max(hi for _, _, _, hi in scaled)
    target_ticks = 3 if pw < 520 else 4
    axis_max, ticks = nice_axis(max_hi, target_ticks=target_ticks)

    out: list[str] = []
    # Subtle Lift shadow + Sail card container
    out.append(
        f'<rect x="{px:.1f}" y="{py + 3:.1f}" width="{pw:.1f}" height="{ph:.1f}" rx="16" '
        f'fill="{tokens.ink}" fill-opacity="0.06"/>'
    )
    out.append(
        f'<rect x="{px:.1f}" y="{py:.1f}" width="{pw:.1f}" height="{ph:.1f}" rx="16" '
        f'fill="{tokens.sail}" stroke="{tokens.lifted_border}" stroke-width="1"/>'
    )
    # Top light edge on Sail (matches --open-lifted-shadow inset 0 0.5px 0 white)
    out.append(
        f'<line x1="{px + 16:.1f}" y1="{py + 1:.1f}" x2="{px + pw - 16:.1f}" y2="{py + 1:.1f}" '
        f'stroke="{tokens.fold}" stroke-opacity="{tokens.fold_alpha:.2f}" stroke-width="1.5"/>'
    )

    pad_x = 22.0 if pw < 520 else 28.0
    pad_top = 18.0 if compact else 24.0
    inner_x = px + pad_x
    inner_w = pw - 2 * pad_x

    # Panel title & direction cue
    subtitle = spec.subtitle
    if spec.unit and pw < 520:
        subtitle = f"{subtitle} ({spec.unit})"
    if spec.metric == "motionmark" and ms.refresh_suffix:
        subtitle = f"{subtitle} · @{ms.refresh_suffix}"
    dir_arrow = "← " if spec.lower_is_better else "→ "
    title_size = 20 if compact else (22 if pw < 520 else 24)
    sub_size = 13 if compact else 14

    out.append(
        f'<text x="{inner_x:.1f}" y="{py + pad_top + title_size * 0.85:.1f}" '
        f'font-family="{FONT_SANS}" font-size="{title_size}" font-weight="700" '
        f'fill="{tokens.ink}" letter-spacing="-0.3">{_esc(spec.title)}</text>'
    )

    # Sample count pill (n = matched valid rounds) on top right of panel
    n_val = rows[0].n
    n_label = f"n = {n_val}"
    pill_w = 66.0 if n_val < 10 else 76.0
    pill_h = 26.0 if compact else 28.0
    pill_x = px + pw - pad_x - pill_w
    pill_y = py + pad_top - 2.0
    out.append(
        f'<rect x="{pill_x:.1f}" y="{pill_y:.1f}" width="{pill_w:.1f}" height="{pill_h:.1f}" '
        f'rx="8" fill="{tokens.element_bg}" stroke="{tokens.line}" stroke-width="1"/>'
    )
    out.append(
        f'<text x="{pill_x + pill_w / 2:.1f}" y="{pill_y + pill_h * 0.69:.1f}" text-anchor="middle" '
        f'font-family="{FONT_SANS}" font-size="13" font-weight="700" fill="{tokens.text}">{_esc(n_label)}</text>'
    )

    sub_color = tokens.text_quiet if spec.lower_is_better else tokens.sky
    out.append(
        f'<text x="{inner_x:.1f}" y="{py + pad_top + title_size + (14 if compact else 18):.1f}" '
        f'font-family="{FONT_SANS}" font-size="{sub_size}" font-weight="500" '
        f'fill="{sub_color}">{_esc(dir_arrow + subtitle)}</text>'
    )

    header_bottom = py + pad_top + title_size + (26 if compact else 32)
    # Subtle hairline under panel header
    out.append(
        f'<line x1="{inner_x:.1f}" y1="{header_bottom:.1f}" x2="{inner_x + inner_w:.1f}" y2="{header_bottom:.1f}" '
        f'stroke="{tokens.line}" stroke-width="1"/>'
    )

    # Column geometry inside panel
    if compact:
        name_w = 88.0
        val_w = 188.0
        gap_l, gap_r = 10.0, 14.0
        axis_h = 30.0
    elif pw < 520:
        name_w = 84.0
        val_w = 108.0
        gap_l, gap_r = 8.0, 12.0
        axis_h = 36.0
    else:
        name_w = 106.0
        val_w = 152.0
        gap_l, gap_r = 12.0, 16.0
        axis_h = 38.0

    plot_x = inner_x + name_w + gap_l
    plot_w = inner_w - name_w - gap_l - gap_r - val_w
    val_right_x = inner_x + inner_w
    plot_top = header_bottom + (10.0 if compact else 16.0)
    plot_bottom = py + ph - axis_h - (10.0 if compact else 16.0)
    plot_h = plot_bottom - plot_top

    # Zero-based gridlines & x-axis ticks
    tick_y = plot_bottom + (20.0 if compact else 24.0)
    for ti, tv in enumerate(ticks):
        tx = plot_x + (tv / axis_max) * plot_w
        if ti == 0:
            out.append(
                f'<line x1="{tx:.1f}" y1="{plot_top - 4:.1f}" x2="{tx:.1f}" y2="{plot_bottom + 4:.1f}" '
                f'stroke="{tokens.separator}" stroke-opacity="{tokens.separator_alpha:.2f}" stroke-width="1.5"/>'
            )
        else:
            out.append(
                f'<line x1="{tx:.1f}" y1="{plot_top - 2:.1f}" x2="{tx:.1f}" y2="{plot_bottom + 3:.1f}" '
                f'stroke="{tokens.line}" stroke-width="1"/>'
            )
        t_lbl = fmt_tick(tv)
        if ti == len(ticks) - 1 and spec.unit and pw >= 520:
            t_lbl = f"{t_lbl} {spec.unit}"
        anchor = "start" if ti == 0 else ("end" if ti == len(ticks) - 1 else "middle")
        out.append(
            f'<text x="{tx:.1f}" y="{tick_y:.1f}" text-anchor="{anchor}" '
            f'font-family="{FONT_SANS}" font-size="{12 if compact else 13}" '
            f'fill="{tokens.text_quiet}">{_esc(t_lbl)}</text>'
        )

    # Rows (bars + min-max whiskers + labels)
    n_rows = len(scaled)
    # Keep comfortable vertical spacing even when fewer browsers ran (e.g. hidden = 3 browsers)
    max_row_h = 56.0 if compact else 78.0
    row_h = min(max_row_h, plot_h / max(1, n_rows))
    used_h = row_h * n_rows
    rows_y0 = plot_top + (plot_h - used_h) / 2.0

    bar_h = min(22.0 if compact else 32.0, row_h * 0.56)
    name_font = 15 if compact else (16 if pw < 520 else 18)
    val_font = 15 if compact else (16 if pw < 520 else 18)
    rng_font = 12 if compact else 13

    for idx, (row, med_s, lo_s, hi_s) in enumerate(scaled):
        ry = rows_y0 + idx * row_h
        cy = ry + row_h / 2.0
        is_open = row.browser == "open"

        # Subtle highlight band for Open row so wins, ties, and losses are all equally scannable
        if is_open:
            band_pad = 2.0 if compact else 5.0
            out.append(
                f'<rect x="{inner_x - 8:.1f}" y="{ry + band_pad:.1f}" '
                f'width="{inner_w + 16:.1f}" height="{row_h - 2 * band_pad:.1f}" '
                f'rx="8" fill="{tokens.row_open_bg}"/>'
            )

        # Plain browser name only (never logos or icons)
        name_color = tokens.flame if is_open else tokens.text
        name_weight = "700" if is_open else "500"
        out.append(
            f'<text x="{inner_x:.1f}" y="{cy + name_font * 0.35:.1f}" '
            f'font-family="{FONT_SANS}" font-size="{name_font}" font-weight="{name_weight}" '
            f'fill="{name_color}">{_esc(row.display_name)}</text>'
        )

        # Median bar (zero-based)
        bar_w = max(0.0, (med_s / axis_max) * plot_w)
        bar_y = cy - bar_h / 2.0
        bar_fill = tokens.flame if is_open else tokens.bar_other_on_sail
        bar_path = _rounded_right_bar_path(plot_x, bar_y, bar_w, bar_h, 5.0 if compact else 6.0)
        if bar_path:
            out.append(f'<path d="{bar_path}" fill="{bar_fill}"/>')

        # Min–max range whisker
        x_lo = plot_x + (lo_s / axis_max) * plot_w
        x_med = plot_x + bar_w
        x_hi = plot_x + (hi_s / axis_max) * plot_w
        cap_half = bar_h * 0.28
        w_stroke = 2.0 if compact else 2.4

        if x_hi - x_lo >= 1.5:
            if is_open:
                # High-contrast split whisker: sail inside flame bar, ink outside flame bar
                if x_med - x_lo >= 0.5:
                    out.append(
                        f'<line x1="{x_lo:.1f}" y1="{cy:.1f}" x2="{x_med:.1f}" y2="{cy:.1f}" '
                        f'stroke="{tokens.sail}" stroke-width="{w_stroke:.1f}" stroke-linecap="butt"/>'
                    )
                    out.append(
                        f'<line x1="{x_lo:.1f}" y1="{cy - cap_half:.1f}" x2="{x_lo:.1f}" y2="{cy + cap_half:.1f}" '
                        f'stroke="{tokens.sail}" stroke-width="{w_stroke:.1f}" stroke-linecap="round"/>'
                    )
                if x_hi - x_med >= 0.5:
                    out.append(
                        f'<line x1="{x_med:.1f}" y1="{cy:.1f}" x2="{x_hi:.1f}" y2="{cy:.1f}" '
                        f'stroke="{tokens.ink}" stroke-width="{w_stroke:.1f}" stroke-linecap="butt"/>'
                    )
                    out.append(
                        f'<line x1="{x_hi:.1f}" y1="{cy - cap_half:.1f}" x2="{x_hi:.1f}" y2="{cy + cap_half:.1f}" '
                        f'stroke="{tokens.ink}" stroke-width="{w_stroke:.1f}" stroke-linecap="round"/>'
                    )
            else:
                out.append(
                    f'<line x1="{x_lo:.1f}" y1="{cy:.1f}" x2="{x_hi:.1f}" y2="{cy:.1f}" '
                    f'stroke="{tokens.ink}" stroke-width="{w_stroke:.1f}" stroke-linecap="butt"/>'
                )
                out.append(
                    f'<line x1="{x_lo:.1f}" y1="{cy - cap_half:.1f}" x2="{x_lo:.1f}" y2="{cy + cap_half:.1f}" '
                    f'stroke="{tokens.ink}" stroke-width="{w_stroke:.1f}" stroke-linecap="round"/>'
                )
                out.append(
                    f'<line x1="{x_hi:.1f}" y1="{cy - cap_half:.1f}" x2="{x_hi:.1f}" y2="{cy + cap_half:.1f}" '
                    f'stroke="{tokens.ink}" stroke-width="{w_stroke:.1f}" stroke-linecap="round"/>'
                )
        elif bar_w > 2.0:
            # Zero-spread deterministic metric (e.g. disk or viewport area): tiny crisp tick at median
            tick_col = tokens.sail if is_open else tokens.ink
            out.append(
                f'<line x1="{max(plot_x + 2, x_med - 2):.1f}" y1="{cy - cap_half:.1f}" '
                f'x2="{max(plot_x + 2, x_med - 2):.1f}" y2="{cy + cap_half:.1f}" '
                f'stroke="{tick_col}" stroke-width="1.8" stroke-linecap="round"/>'
            )

        # Value & min–max range text in dedicated right column (guaranteed zero overlap)
        med_txt = fmt_value(med_s, spec)
        lo_txt = fmt_number(lo_s, spec.decimals)
        hi_txt = fmt_number(hi_s, spec.decimals)
        range_txt = f"{lo_txt}–{hi_txt}"
        val_color = tokens.flame if is_open else tokens.ink
        val_weight = "700" if is_open else "600"

        if compact:
            # Single crisp line on wide 2x2 panels: median + quiet (min–max)
            out.append(
                f'<text x="{val_right_x:.1f}" y="{cy + val_font * 0.35:.1f}" text-anchor="end" '
                f'font-family="{FONT_SANS}">'
                f'<tspan font-size="{val_font}" font-weight="{val_weight}" fill="{val_color}">{_esc(med_txt)}</tspan>'
                f'<tspan dx="6" font-size="{rng_font}" font-weight="400" fill="{tokens.text_quiet}">({_esc(range_txt)})</tspan>'
                f"</text>"
            )
        else:
            # Stacked 2-line display on taller 2-col / 3-col panels
            out.append(
                f'<text x="{val_right_x:.1f}" y="{cy - 2.0:.1f}" text-anchor="end" '
                f'font-family="{FONT_SANS}" font-size="{val_font}" font-weight="{val_weight}" '
                f'fill="{val_color}">{_esc(med_txt)}</text>'
            )
            out.append(
                f'<text x="{val_right_x:.1f}" y="{cy + rng_font + 3.0:.1f}" text-anchor="end" '
                f'font-family="{FONT_SANS}" font-size="{rng_font}" font-weight="400" '
                f'fill="{tokens.text_quiet}">{_esc(range_txt)}</text>'
            )

    return f'<g id="panel-{panel_idx}-{_esc(spec.metric)}">' + "".join(out) + "</g>"


def render_card_svg(
    card: CardSpec,
    panels: list[tuple[MetricSpec, MetricSummary]],
    tokens: Tokens,
    mark_paths: str,
    *,
    draft: bool,
    control_passed: bool | None,
    skipped_metrics: list[str],
) -> tuple[str, int, int]:
    """Generate a complete Lift-styled SVG card and return (svg_text, width, height)."""
    y_off = DRAFT_BANNER_HEIGHT if draft else 0
    total_h = BASE_HEIGHT + y_off

    # Collect footer metadata from the metrics shown on this card
    summaries = [ms for _, ms in panels]
    models = sorted({ms.model for ms in summaries})
    macos_vers = sorted({f"{ms.macOS} ({ms.os_build})" for ms in summaries})
    open_builds = sorted(
        {
            f"{ms.open_version} ({ms.open_build})"
            for ms in summaries
            if ms.open_version and ms.open_build
        }
    )
    all_ts = [ts for ms in summaries for ts in ms.timestamps]
    displays = sorted({fmt_display(ms.os_display) for ms in summaries if ms.os_display})
    powers = sorted({ms.power for ms in summaries if ms.power})

    machine_txt = ", ".join(models)
    os_txt = ", ".join(macos_vers)
    open_txt = ", ".join(open_builds) if open_builds else "n/a"
    date_txt = fmt_dates(all_ts)

    right_notes: list[str] = []
    if displays:
        right_notes.append(displays[0])
    if powers:
        right_notes.append(powers[0])
    if control_passed is True:
        right_notes.append("Control verified")
    elif draft and control_passed is False:
        right_notes.append("Control NOT verified")
    if skipped_metrics:
        right_notes.append(f"Omitted: {', '.join(skipped_metrics)}")

    parts: list[str] = []
    parts.append(
        f'<svg xmlns="http://www.w3.org/2000/svg" width="{WIDTH}" height="{total_h}" '
        f'viewBox="0 0 {WIDTH} {total_h}">'
    )
    parts.append(f"<title>Open Desktop — {_esc(card.title)}</title>")

    # Lift weave pattern (exact opacity from Desktop/webui/sidebar/tokens.css --open-weave, 2x scale)
    wo = f"{tokens.weave_opacity:g}"
    parts.append(
        "<defs>"
        '<pattern id="lift-weave" width="6" height="6" patternUnits="userSpaceOnUse">'
        f'<path fill="#000000" fill-opacity="{wo}" d="M0 0h3v1H0zM3 3h3v1H3z"/>'
        f'<path fill="#ffffff" fill-opacity="{wo}" d="M0 3h1v3H0zM3 0h1v3H3z"/>'
        "</pattern>"
        "</defs>"
    )

    # Ground surface + faint weave
    parts.append(f'<rect width="{WIDTH}" height="{total_h}" fill="{tokens.ground}"/>')
    parts.append(f'<rect width="{WIDTH}" height="{total_h}" fill="url(#lift-weave)"/>')

    # Mandatory DRAFT banner when --draft is passed
    if draft:
        parts.append(
            f'<rect x="0" y="0" width="{WIDTH}" height="{DRAFT_BANNER_HEIGHT}" fill="{tokens.sun}"/>'
        )
        parts.append(
            f'<line x1="0" y1="{DRAFT_BANNER_HEIGHT - 2}" x2="{WIDTH}" y2="{DRAFT_BANNER_HEIGHT - 2}" '
            f'stroke="{tokens.flame}" stroke-width="3" stroke-dasharray="10 6"/>'
        )
        parts.append(
            f'<text x="{WIDTH / 2:.1f}" y="{DRAFT_BANNER_HEIGHT * 0.64:.1f}" text-anchor="middle" '
            f'font-family="{FONT_SANS}" font-size="22" font-weight="700" letter-spacing="2.4" '
            f'fill="{tokens.on_sun}">{_esc(DRAFT_BANNER_TEXT)}</text>'
        )

    margin_x = 44.0
    content_w = WIDTH - 2 * margin_x

    # Header: Open's own Twist mark + eyebrow + card title + subtitle
    eyebrow_y = y_off + 52.0
    # Twist mark scaled from 1024 -> 26px in --open-flame
    mark_scale = 26.0 / 1024.0
    parts.append(
        f'<g transform="translate({margin_x:.1f}, {eyebrow_y - 20.0:.1f}) scale({mark_scale:.6f})" '
        f'color="{tokens.flame}">{mark_paths}</g>'
    )
    parts.append(
        f'<text x="{margin_x + 34.0:.1f}" y="{eyebrow_y:.1f}" '
        f'font-family="{FONT_SANS}" font-size="14" font-weight="700" letter-spacing="2.0" '
        f'fill="{tokens.flame}">OPEN DESKTOP  ·  MEASURED COMPARISON</text>'
    )
    parts.append(
        f'<text x="{margin_x:.1f}" y="{y_off + 100.0:.1f}" '
        f'font-family="{FONT_SANS}" font-size="40" font-weight="700" letter-spacing="-0.8" '
        f'fill="{tokens.ink}">{_esc(card.title)}</text>'
    )
    parts.append(
        f'<text x="{margin_x:.1f}" y="{y_off + 132.0:.1f}" '
        f'font-family="{FONT_SANS}" font-size="17" font-weight="400" '
        f'fill="{tokens.text_quiet}">{_esc(card.subtitle)}</text>'
    )

    # Legend pill on top-right of header
    leg_w, leg_h = 492.0, 44.0
    leg_x = WIDTH - margin_x - leg_w
    leg_y = y_off + 64.0
    parts.append(
        f'<rect x="{leg_x:.1f}" y="{leg_y:.1f}" width="{leg_w:.1f}" height="{leg_h:.1f}" '
        f'rx="12" fill="{tokens.sail}" stroke="{tokens.lifted_border}" stroke-width="1"/>'
    )
    # Swatch 1: Open (Flame)
    lx = leg_x + 20.0
    ly = leg_y + leg_h / 2.0
    parts.append(f'<rect x="{lx:.1f}" y="{ly - 7:.1f}" width="16" height="14" rx="4" fill="{tokens.flame}"/>')
    parts.append(
        f'<text x="{lx + 24:.1f}" y="{ly + 5:.1f}" font-family="{FONT_SANS}" font-size="14" '
        f'font-weight="700" fill="{tokens.flame}">Open</text>'
    )
    # Swatch 2: Other browsers
    lx2 = lx + 86.0
    parts.append(
        f'<rect x="{lx2:.1f}" y="{ly - 7:.1f}" width="16" height="14" rx="4" fill="{tokens.bar_other_on_sail}"/>'
    )
    parts.append(
        f'<text x="{lx2 + 24:.1f}" y="{ly + 5:.1f}" font-family="{FONT_SANS}" font-size="14" '
        f'font-weight="500" fill="{tokens.text}">Other browsers</text>'
    )
    # Swatch 3: Median bar + min–max whisker glyph
    lx3 = lx2 + 154.0
    parts.append(
        f'<line x1="{lx3:.1f}" y1="{ly:.1f}" x2="{lx3 + 22:.1f}" y2="{ly:.1f}" '
        f'stroke="{tokens.ink}" stroke-width="2.2"/>'
    )
    parts.append(
        f'<line x1="{lx3:.1f}" y1="{ly - 6:.1f}" x2="{lx3:.1f}" y2="{ly + 6:.1f}" '
        f'stroke="{tokens.ink}" stroke-width="2.2" stroke-linecap="round"/>'
    )
    parts.append(
        f'<line x1="{lx3 + 22:.1f}" y1="{ly - 6:.1f}" x2="{lx3 + 22:.1f}" y2="{ly + 6:.1f}" '
        f'stroke="{tokens.ink}" stroke-width="2.2" stroke-linecap="round"/>'
    )
    parts.append(
        f'<text x="{lx3 + 32:.1f}" y="{ly + 5:.1f}" font-family="{FONT_SANS}" font-size="14" '
        f'font-weight="500" fill="{tokens.text_quiet}">Bar = median · Min–max</text>'
    )

    # Top stitched Lift seam (5px thread / 3px cloth at 2x = 10 6)
    seam_top_y = y_off + 156.0
    parts.append(
        f'<line x1="{margin_x:.1f}" y1="{seam_top_y + 2:.1f}" x2="{WIDTH - margin_x:.1f}" y2="{seam_top_y + 2:.1f}" '
        f'stroke="{tokens.fold}" stroke-opacity="{tokens.fold_alpha:.2f}" stroke-width="2"/>'
    )
    parts.append(
        f'<line x1="{margin_x:.1f}" y1="{seam_top_y:.1f}" x2="{WIDTH - margin_x:.1f}" y2="{seam_top_y:.1f}" '
        f'stroke="{tokens.separator}" stroke-opacity="{tokens.separator_alpha:.2f}" '
        f'stroke-width="2" stroke-dasharray="10 6"/>'
    )

    # Main panels
    panels_y = y_off + 178.0
    panels_h = 720.0
    boxes = _panel_boxes(len(panels), margin_x, panels_y, content_w, panels_h)
    for idx, ((spec, ms), box) in enumerate(zip(panels, boxes)):
        parts.append(render_panel(spec, ms, box, tokens, idx))

    # Bottom stitched Lift seam
    seam_bot_y = y_off + 918.0
    parts.append(
        f'<line x1="{margin_x:.1f}" y1="{seam_bot_y + 2:.1f}" x2="{WIDTH - margin_x:.1f}" y2="{seam_bot_y + 2:.1f}" '
        f'stroke="{tokens.fold}" stroke-opacity="{tokens.fold_alpha:.2f}" stroke-width="2"/>'
    )
    parts.append(
        f'<line x1="{margin_x:.1f}" y1="{seam_bot_y:.1f}" x2="{WIDTH - margin_x:.1f}" y2="{seam_bot_y:.1f}" '
        f'stroke="{tokens.separator}" stroke-opacity="{tokens.separator_alpha:.2f}" '
        f'stroke-width="2" stroke-dasharray="10 6"/>'
    )

    # Clean footer: machine, macOS version, Open build ID, measurement date
    footer_y1 = y_off + 950.0
    footer_y2 = y_off + 974.0
    sep = "&#160;&#160;·&#160;&#160;"
    parts.append(
        f'<text x="{margin_x:.1f}" y="{footer_y1:.1f}" font-family="{FONT_SANS}" font-size="14" '
        f'fill="{tokens.text_quiet}">'
        f'<tspan font-weight="700" fill="{tokens.text}">Machine:</tspan>&#160;{_esc(machine_txt)}'
        f'{sep}<tspan font-weight="700" fill="{tokens.text}">macOS:</tspan>&#160;{_esc(os_txt)}'
        f'{sep}<tspan font-weight="700" fill="{tokens.text}">Open:</tspan>&#160;{_esc(open_txt)}'
        f'{sep}<tspan font-weight="700" fill="{tokens.text}">Measured:</tspan>&#160;{_esc(date_txt)}'
        f"</text>"
    )
    parts.append(
        f'<text x="{margin_x:.1f}" y="{footer_y2:.1f}" font-family="{FONT_SANS}" font-size="13" '
        f'fill="{tokens.text_quiet}">Zero-based axes · Matched valid rounds only · Equal conditions on one quiet machine'
        f'{" · " + _esc(" · ".join(right_notes)) if right_notes else ""}</text>'
    )

    parts.append("</svg>\n")
    return "".join(parts), WIDTH, total_h


class _RsvgRectangle(ctypes.Structure):
    _fields_ = [
        ("x", ctypes.c_double),
        ("y", ctypes.c_double),
        ("width", ctypes.c_double),
        ("height", ctypes.c_double),
    ]


class _GError(ctypes.Structure):
    _fields_ = [
        ("domain", ctypes.c_uint32),
        ("code", ctypes.c_int),
        ("message", ctypes.c_char_p),
    ]


def _rasterize_librsvg(svg_bytes: bytes, png_path: Path, width: int, height: int) -> bool:
    rsvg_lib = ctypes.util.find_library("rsvg-2")
    cairo_lib = ctypes.util.find_library("cairo")
    gobj_lib = ctypes.util.find_library("gobject-2.0")
    glib_lib = ctypes.util.find_library("glib-2.0")
    if not (rsvg_lib and cairo_lib and gobj_lib and glib_lib):
        return False

    rsvg = ctypes.CDLL(rsvg_lib)
    cairo = ctypes.CDLL(cairo_lib)
    gobj = ctypes.CDLL(gobj_lib)
    glib = ctypes.CDLL(glib_lib)

    rsvg.rsvg_handle_new_from_data.argtypes = [ctypes.c_char_p, ctypes.c_size_t, ctypes.POINTER(ctypes.POINTER(_GError))]
    rsvg.rsvg_handle_new_from_data.restype = ctypes.c_void_p
    rsvg.rsvg_handle_render_document.argtypes = [
        ctypes.c_void_p,
        ctypes.c_void_p,
        ctypes.POINTER(_RsvgRectangle),
        ctypes.POINTER(ctypes.POINTER(_GError)),
    ]
    rsvg.rsvg_handle_render_document.restype = ctypes.c_bool
    gobj.g_object_unref.argtypes = [ctypes.c_void_p]
    glib.g_error_free.argtypes = [ctypes.POINTER(_GError)]

    cairo.cairo_image_surface_create.argtypes = [ctypes.c_int, ctypes.c_int, ctypes.c_int]
    cairo.cairo_image_surface_create.restype = ctypes.c_void_p
    cairo.cairo_create.argtypes = [ctypes.c_void_p]
    cairo.cairo_create.restype = ctypes.c_void_p
    cairo.cairo_surface_write_to_png.argtypes = [ctypes.c_void_p, ctypes.c_char_p]
    cairo.cairo_surface_write_to_png.restype = ctypes.c_int
    cairo.cairo_destroy.argtypes = [ctypes.c_void_p]
    cairo.cairo_surface_destroy.argtypes = [ctypes.c_void_p]

    err = ctypes.POINTER(_GError)()
    handle = rsvg.rsvg_handle_new_from_data(svg_bytes, len(svg_bytes), ctypes.byref(err))
    if not handle:
        msg = err.contents.message.decode("utf-8", "replace") if err else "unknown librsvg error"
        if err:
            glib.g_error_free(err)
        raise RuntimeError(f"librsvg failed to parse SVG: {msg}")

    surface = cairo.cairo_image_surface_create(0, width, height)  # CAIRO_FORMAT_ARGB32
    cr = cairo.cairo_create(surface)
    try:
        viewport = _RsvgRectangle(0.0, 0.0, float(width), float(height))
        err = ctypes.POINTER(_GError)()
        if not rsvg.rsvg_handle_render_document(handle, cr, ctypes.byref(viewport), ctypes.byref(err)):
            msg = err.contents.message.decode("utf-8", "replace") if err else "unknown render error"
            if err:
                glib.g_error_free(err)
            raise RuntimeError(f"librsvg failed to render SVG: {msg}")
        status = cairo.cairo_surface_write_to_png(surface, str(png_path).encode("utf-8"))
        if status != 0:
            raise RuntimeError(f"cairo_surface_write_to_png failed with status {status}")
    finally:
        cairo.cairo_destroy(cr)
        cairo.cairo_surface_destroy(surface)
        gobj.g_object_unref(handle)
    return True


def rasterize_svg(svg_path: Path, png_path: Path, width: int, height: int) -> None:
    """Rasterize an SVG file to a crisp 2x PNG using local native SVG tooling."""
    svg_bytes = svg_path.read_bytes()
    if _rasterize_librsvg(svg_bytes, png_path, width, height):
        return
    if shutil.which("rsvg-convert"):
        subprocess.run(
            ["rsvg-convert", "-w", str(width), "-h", str(height), "-o", str(png_path), str(svg_path)],
            check=True,
        )
        return
    if shutil.which("resvg"):
        subprocess.run(
            ["resvg", "-w", str(width), "-h", str(height), str(svg_path), str(png_path)],
            check=True,
        )
        return
    raise RuntimeError("No local SVG rasterizer found (need librsvg-2 + libcairo, rsvg-convert, or resvg)")


def parse_args(argv: list[str] | None = None) -> argparse.Namespace:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("run_dir", type=Path, help="Benchmark run directory (night root or single metric)")
    parser.add_argument("out_dir", type=Path, help="Output directory for generated SVG and 2x PNG cards")
    parser.add_argument(
        "--cards",
        default=",".join(CARD_ORDER),
        help=f"Comma-separated subset of {','.join(CARD_ORDER)} (default: all)",
    )
    parser.add_argument(
        "--draft",
        action="store_true",
        help="Allow non-publishable or partial runs and stamp a DRAFT — NOT FOR PUBLICATION banner",
    )
    parser.add_argument(
        "--tokens",
        type=Path,
        default=DEFAULT_TOKENS,
        help="Path to Desktop/webui/sidebar/tokens.css",
    )
    parser.add_argument(
        "--mark",
        type=Path,
        default=DEFAULT_MARK,
        help="Path to brand/lift/mark/one-color-small.svg",
    )
    return parser.parse_args(argv)


def main(argv: list[str] | None = None) -> int:
    args = parse_args(argv)
    card_names = [c.strip() for c in args.cards.split(",") if c.strip()]
    unknown = [c for c in card_names if c not in CARDS]
    if not card_names or unknown:
        print(f"error: unknown card(s): {', '.join(unknown)}; valid: {', '.join(CARD_ORDER)}", file=sys.stderr)
        return 2

    tokens = load_tokens(args.tokens.expanduser().resolve(strict=True))
    mark_paths = load_mark_paths(args.mark.expanduser().resolve(strict=True))
    metrics = discover_metrics(args.run_dir.expanduser().resolve())

    if not args.draft:
        reasons = check_publication_guard(args.run_dir.expanduser().resolve(), metrics, card_names)
        if reasons:
            print("REFUSED: benchmark run is not publishable (pass --draft for draft charts):", file=sys.stderr)
            for reason in reasons:
                print(f"  - {reason}", file=sys.stderr)
            return 1

    ctrl = metrics.get("control")
    control_passed: bool | None = None
    if ctrl is not None and ctrl.control_outcomes:
        control_passed = ctrl.matched_rounds >= MIN_MATCHED_ROUNDS and all(
            bool(o["repeat_ok"] and o["delay_ok"]) for o in ctrl.control_outcomes.values()
        )
    elif ctrl is not None:
        control_passed = False

    rendered: list[tuple[str, Path, Path]] = []
    args.out_dir.mkdir(parents=True, exist_ok=True)

    for name in card_names:
        card = CARDS[name]
        panels: list[tuple[MetricSpec, MetricSummary]] = []
        skipped: list[str] = []
        for spec in card.metrics:
            ms = metrics.get(spec.metric)
            if ms is None or spec.field not in ms.rows_by_field or not ms.rows_by_field[spec.field]:
                skipped.append(spec.metric)
                continue
            panels.append((spec, ms))
        if not panels:
            print(f"skip {name}: no matched valid metrics available ({', '.join(skipped)})", file=sys.stderr)
            continue
        svg_text, width, height = render_card_svg(
            card,
            panels,
            tokens,
            mark_paths,
            draft=args.draft,
            control_passed=control_passed,
            skipped_metrics=skipped,
        )
        svg_path = args.out_dir / f"{name}.svg"
        png_path = args.out_dir / f"{name}.png"
        svg_path.write_text(svg_text, encoding="utf-8")
        rasterize_svg(svg_path, png_path, width, height)
        rendered.append((name, svg_path, png_path))
        mode_tag = "DRAFT" if args.draft else "PUBLISHABLE"
        print(f"rendered [{mode_tag}] {name}: {svg_path} & {png_path} ({width}x{height})")

    if not rendered:
        print("error: no cards could be rendered from the available matched valid metrics", file=sys.stderr)
        return 1
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
