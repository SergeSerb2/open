# Browser comparisons on one Mac

**Open build 68a72401a657 is NOT PUBLISHABLE.** It has DCHECKs on, no official
build, no PGO and no ThinLTO. See `Desktop/tools/remote/args.gn`. Keep all
figures out of the film until the optimized build, the controls and every
browser's setup have been verified on the same quiet machine.

## Run on the M1

Use the visual lane's Python 3.12 environment with `websocket-client` and
`marionette_driver`. The current M1 copy is in `~/Developer/open-desktop-bench/code`.
The build queue script is the repository copy already on that machine.
Check the queue before a long job. Give the build lane priority.

```sh
cd ~/Developer/open-desktop-bench
source ~/Developer/open-visual/venv/bin/activate
export BENCH_HEAVY="$HOME/Developer/open-desktop-builds/loop-65/tools/machine/heavy.sh"
"$(dirname "$BENCH_HEAVY")/queue.sh"
python code/bench.py run runs/control-01 chrome control --seed 729
python code/summary.py runs/control-01
python code/bench.py run runs/nav-01 open,chrome,floorp navigation --seed 2212
python code/summary.py runs/nav-01
```

Use a new output directory each time. A single ID works for a diagnostic.
For comparisons, put **all** browsers in the same command. The plan shuffles
the browser order in each round and records the seed and the Python source
digest. Use `--rounds N` to schedule more than five. An absent seed is random.
Do not pool runs. The summary returns nonzero for fewer than five complete
rounds or failed controls. It drops the entire matched round when any browser
or control is missing or invalid. IQR is Q3 minus Q1 with inclusive quartiles.

Setup on a new machine, once per empty destination, uses `python code/bench.py
prepare` for the suites and `python code/apps.py vivaldi floorp ardia` for
additional browsers. Both are already staged on the M1. The official browser
URLs, sizes and available SHA-256 digests are pinned in `downloads.json` from
the 2026-12-22 comparison research. The folders under `apps/` are never
overwritten. Both `codesign --verify --deep` and the `spctl` assessment must
pass before a downloaded browser runs. Do not change quarantine or answer
permission dialogs. Stop on a permission prompt. Do not sign in. An unexpected
tab, a missing page or a driver error stops further attempts for that browser.

## Overnight on the M1

Use a private copy of these files in `night/` under the benchmark directory.
Use the Python environment and `BENCH_HEAVY` above. Check the queue first.

```sh
python night/night.py runs/dry-02 --browsers open,chrome,vivaldi,floorp --open-app /path/to/Chromium.app --dry-run
python night/night.py runs/night-20270101 --browsers open,chrome,zen,helium,brave,vivaldi,floorp --open-app /path/to/Chromium.app
cat runs/night-20270101/status.json
tail -1 runs/night-20270101/waiting.jsonl
# To stop only this run
touch runs/night-20270101/STOP
```

Choose unused paths for new runs. Pass `--open-app` (or set `BENCH_OPEN_APP`)
to point at the Open Desktop bundle under test; `night.json` records it for every
worker. A dry run stays in the foreground for one cycle. A busy cycle writes
`rejected.json` before any launch. The regular command detaches from SSH, keeps
the M1 awake with a PID-bound caffeinate assertion and stops at 07:00 Mac time
(or `--until HH:MM`) or after five rounds of each metric.
`control` runs on one reference browser (`chrome` when present, 15 samples) to
verify machine stability and the 200 ms clock calibration before running
interleaved rounds for all browsers in priority order: `cold`, `warm`,
`navigation`, `memory1`, `memory10`, `cpu`, `area`, `hidden`, `disk`,
`memory30`, `speedometer`, `jetstream`, `motionmark`. Each eligible app gets a
disposable, uncounted warmup launch. The first counted attempt waits for ten
minutes without competing tickets or screen jobs. At 23:30 that extra grace
period ends. Occupied locks and machine limits always take priority. Each
ticket uses nonblocking screen acquisition.

The wait log records short kernel names and CPU percentages each minute.
Scanners (syspolicyd, corespotlightd and XProtect) must total less than
1% CPU at preflight and launch. Full `codesign --verify --deep` and `spctl`
signature checks run once per app at warmup, and each subsequent counted sample
checks the SHA-256 digest of `Contents/Info.plist` and
`Contents/_CodeSignature/CodeResources` so `spctl` does not repeatedly wake
`syspolicyd`. Never edit the live copy during a run.

Inspect `warmup-*.json` and `runner.log` for setup failures. Each metric
has a shuffled plan and immutable `attempt-*.json` files. Environmental
rejections retry the same slot after releasing both locks. The final attempt
also has a `sample-*.json` link for `python night/summary.py runs/night-20261222/control`.
Run the control summary before interpreting other metrics. A missed first
window or wrong initial bounds invalidates that startup observation. It
does not disqualify subsequent measurements with verified resized windows.

### M1 setup evidence, 2026-12-22

- VERIFIED in `runs/night-verify/digests`, `*.image.sign`, `*.copy.sign`
  and `*.spctl`. Helium, Brave and Zen 1.27.1b matched the pinned SHA-256.
  Gatekeeper accepted all six apps. Strict codesign rejected all six with
  “resource fork, Finder information, or similar detritus not allowed” and
  “Disallowed xattr com.apple.FinderInfo”. None was launched. Ardia failed
  the visible window check after 60 seconds (`ardia.probe8`).
- VERIFIED in `chrome.probe` and `*.probe9`. macOS clamped the requested
  900-point height to 877. Open, Chrome, Vivaldi and Floorp all met the
  new exact 1440 × 840 bounds after resize on the 1512 × 982 2x display.
  All four passed foreground navigation and background loading in uncounted
  probes. Initial size and paint order can still fail on Open and Chrome.
- VERIFIED in `chrome.probe4` and `floorp.probe4`. The live coalition count,
  census, `ps` PID rows and `footprint --noCategories -f bytes` PID sets
  agreed for 14 Chrome and 15 Floorp processes. No children or responsible
  processes were outside either group. The summed per-PID byte counts
  differed by 0 and 98,304 respectively across successive snapshots.
  These probes under load are coverage checks only.

Zen 1.27 and Open Desktop both route an external or command-line URL to a small
window of its own by default (Open's `open.space_routing` was adapted from
Zen's `ZenSpaceRoutingManager.sys.mjs`). The harness sets each browser's own
main-window routing preference (`most-recent-space`) so every browser launches
its main window and does the same work, and records it with the other settings
of the sample. It also switches off Zen's toolbar for developers, which only
local addresses get. During `warm` priming, Chromium browsers close the priming tab before
`Browser.close` so session-restoring browsers (Open, Brave, Vivaldi) do not
reopen the dead priming URL alongside the warm-start fixture.

## Comparison charts

`charts.py` renders Lift-styled SVG and 2x PNG (`1600×1000`, or `1600×1064` with
the draft banner) comparison cards from a benchmark run directory. It reads
every color directly from `Desktop/webui/sidebar/tokens.css`, embeds Open's own
small Twist mark in the header, uses plain browser names only, and reuses
`summary.py`'s matched-round `VALID` filtering, control checks, and median/IQR
math.

```sh
# Publishable run (refuses unless control passed, n >= 5 matched valid rounds,
# and status/plan/samples are all marked PUBLISHABLE):
python3 Desktop/tests/bench/charts.py runs/<publishable-run> out/charts

# Preliminary or partial run (stamps "DRAFT — NOT FOR PUBLICATION" on every card
# and skips cards/panels whose metrics have not completed yet):
python3 Desktop/tests/bench/charts.py runs/night-20270101 out/charts-draft --draft

# Render a subset of cards:
python3 Desktop/tests/bench/charts.py runs/<run> out/charts --cards startup,memory
```

Generated cards:

- `startup` (`startup.svg`, `startup.png`): Cold and warm `visible_paint_ms` (lower is better).
- `memory` (`memory.svg`, `memory.png`): Physical memory footprint at 1, 10, and 30 tabs (lower is better).
- `efficiency` (`efficiency.svg`, `efficiency.png`): Navigation latency, 60 s idle CPU (11 tabs), hidden-sidebar viewport area (`hidden`, higher is better), and allocated disk size.
- `benchmarks` (`benchmarks.svg`, `benchmarks.png`): Speedometer 3.1, JetStream 3.0, and MotionMark 1.3.1 (higher is better).

Every bar chart uses a zero-based axis, sorts browsers honestly (showing ties
and losses as measured), draws median bars with min–max whiskers and matched
sample counts `n`, and prints machine, macOS version, Open build ID, and
measurement date in the footer. PNG rasterization uses local `librsvg-2` +
`libcairo` (via `ctypes`), `rsvg-convert`, or `resvg`, with no extra Python or
npm packages. Pass `--tokens` and `--mark` if running a copied `charts.py`
outside the repository tree.

## What a sample means

| Metric | Measurement |
| --- | --- |
| `cold` | New process, fresh disposable profile. No attempt to evict macOS file caches. |
| `warm` | Prime a new disposable profile with the local fixture, quit the process, wait two seconds and launch again with that used profile. |
| `navigation` | Page script supplies a URL to location.assign. Compare performance.timeOrigin + performance.now() across same-origin pages. No driver round trip or address-bar typing in the interval. |
| `control` | Shuffle two independent baseline arms and a 200 ms server delay in every round. The median gap must fit both IQRs. The delayed median minus the mean of baseline medians must be within one 60 Hz frame of 200 ms. |
| `memory1`, `memory10`, `memory30` | Sum of physical footprints in bytes after 60 s idle with that many local tabs including the front tab. |
| `cpu` | One foreground fixture plus ten loaded background fixtures. Settle 60 s, then measure aggregate CPU seconds over 60 s. |
| `speedometer`, `jetstream`, `motionmark` | Displayed scores from unmodified WebKit Speedometer 3.1, JetStream 3.0 and MotionMark 1.3.1. Release SHAs and selectors are in `fixtures.py`. The server checks clean trees, serves the release files on loopback and records HTTP errors. MotionMark uses the same window as the other rows. Only compare runs with matching detected frame rate. |
| `disk` | Allocated bundle bytes from du -sk, one bundle per invocation. Includes shipped architectures. Excludes the profile and installer. APFS clones need not consume that much additional space. |
| `area`, `hidden` | Inner width, height and area in CSS pixels. Open and Zen use their Compact Mode startup preference for hidden and must gain width against a separate default launch. Stock Chrome starts without a visible side panel. |

Launch time starts just before invoking LaunchServices with `open -n`. Poll
CGWindowList on a separate thread from before dispatch, waiting 2 ms between
observations. Keep the first layer-zero, nontransparent window for the new
PID with the exact binary and unique profile argument. The page endpoint is
receipt of a POST after two requestAnimationFrame callbacks. This gives one
paint opportunity and includes loopback delivery. It cannot prove physical
scanout. On macOS, Chromium (`kAlphaInsteadOfCATransaction`) keeps `NSWindow`
at `alphaValue = 0` until the first composited frame arrives, so the renderer
POST can arrive slightly before `kCGWindowAlpha > 0`. The harness records
`window_ms`, `paint_ms` and `visible_paint_ms = max(window_ms, paint_ms)` for
every browser. Never label a fresh-profile start as an empty OS cache.

Hardware display geometry is read from CoreGraphics (`os_display`) and verified
identically across browsers in `summary.py`, because privacy features such as
Brave's fingerprinting protection spoof JavaScript `window.screen`.

CDP and Marionette set geometry and manage tabs. The idle fixtures have the
same origin and contents in every browser. No Open socket, extensions,
system input or screen pixels are used. Tab creation and switching have no
timing row because the drivers do different work to create and focus a tab.
Browser service requests outside the fixtures remain at defaults and are
uncounted. There is no equivalent low-cost observer across these engines.

## Process accounting and rejection

LaunchServices gives an app a resource coalition. Scan all PIDs with
`proc_pidinfo(PROC_PIDCOALITIONINFO)` and include the whole resource
coalition, including launchd-parented XPC services. Reject a pre-existing
coalition, children or responsible processes outside it, inaccessible members,
or a mismatch against the kernel's live task count. Record each PID's
`proc_pid_rusage(RUSAGE_INFO_V0).ri_phys_footprint`. CPU uses the coalition
cpu_time delta in Mach ticks converted with mach_timebase_info. This includes
helpers that exit between snapshots. Shared system daemons outside the
coalition cannot be apportioned reliably. The probes use private macOS ABIs.
Recheck them after OS changes. See XNU `bsd/sys/proc_info_private.h`,
`bsd/sys/resource.h` and `osfmk/mach/coalition.h`.

Reject busy attempts before taking a slot. Each remaining sample separately
acquires the exclusive heavy ticket and `/usr/bin/lockf -k
/tmp/open-onscreen-e2e.lock`. Require two load1 readings at most 3.5 ten
seconds apart before a browser starts. After the start load1 contains that
browser's own work: record it, but never drop a sample for it. Record machine, OS, browser version, settings, power, load,
pressure and thermal state. Repeat checks around each sample and every five
seconds in long measurements. Reject abnormal pressure, serious or critical
thermal state, CPU limits or power changes. Keep raw JSON private. Require
1440 × 840 on screen, a visible focused fixture and the expected tab count.
No retry overwrites a result. A failed control rules out a comparison.

## First check, 2026-12-22

**VERIFIED** with `python code/summary.py runs/first runs/check runs/others runs/ardia`
on MacBookPro18,3, macOS 27.2 (26B123), AC power. Every attempt failed
preflight before a browser could start. The summary excluded rounds 1–5
in each directory and returned 1. No Mac median exists.

| Directory | Metric and browser IDs | Load1 | Valid | INVALID |
| --- | --- | ---: | ---: | ---: |
| first | navigation, open chrome zen | 28.37 | 0 | 15 |
| check | control, chrome A B delay | 13.07 | 0 | 15 |
| others | navigation, aside dia vivaldi floorp | 13.07 | 0 | 20 |
| ardia | navigation, ardia | 10.95 | 0 | 5 |

**VERIFIED** with `uptime`, `sysctl kern.memorystatus_vm_pressure_level`,
`ps -Aco pid,etime,%cpu,comm -r` and `queue.sh`. Spot checks between
19:02 and 19:18 local ranged from load 6.04 to 37.20, pressure 1–2.
At 19:05 two ffmpeg jobs each used over 180% CPU. At 19:12 mediaanalysisd
had run for 31 minutes at that point and used 92% CPU in the snapshot.
At 19:18 the VM used 91% and the build lane was running visible Chromium
tests. Process ages do not establish continuous CPU use. Nothing was stopped.

**VERIFIED** by `codesign --verify --deep --strict` and
`spctl --assess --type execute -vv`. Aside, Dia, Vivaldi, Floorp, Orion and
Ardia passed. Gatekeeper accepted Helium and Brave, but strict signature
verification rejected com.apple.FinderInfo on nested helpers. Leave both
untouched. The updated vendor research identifies setup accounts for Aside
and Dia, so the runner now excludes them from browser launches. Orion lacks
a verified profile switch. The installed Zen is 1.25.1b. Do not substitute
results for the newer reference.

**INCONCLUSIVE** for the Mac. A separate Linux headless Chromium diagnostic
ran the loopback fixtures and all three official suite pages to displayed
scores. In a five-round pilot with an extra background tab the repeat gap
was 11.3 ms, above the smaller 6.1 ms IQR. The single-tab diagnostic used
the harness's control order (seed 729, ten rounds), CDP and a fresh process
and profile per attempt. Baseline medians were 44.55 and 68.20 ms, IQRs
25.42 and 30.05 ms. The delayed median was 256.20 ms, a 199.825 ms shift.
This checks the timing signal only. The VM was noisy and these observations
do not enter any Mac summary.

**NOT VERIFIED** on a live Mac browser. Startup, navigation, controls,
viewport, process coverage, scores and disk figures still need a quiet run.
There is no evidence for a performance ranking or a cause of any loss.
