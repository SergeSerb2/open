# P2 · Views toolbar with a WebUI sidebar and overlay

**Recommendation for [decision 7](../DECISIONS.md) — keep the toolbar and address field in Views.** P1 Views passed the next-letter check 20/20. Default Webium passed 0/20. P2 kept the native field and demonstrated a window-level edit after Cmd+L with a separate WebUI sidebar. The exact next-letter check is still **NOT VERIFIED** in P2. Keep the overlay provisional. It adds one renderer per window even when it shows only one button. Native hit routing and presentation still need evidence.

Apple M5 Pro, macOS 27.2.1 (26B131), arm64, 2026-12-14. The Chromium checkout was `160.0.8195.19` at `5a8465c2f0d8a642643ed08b19b7070c354b5cad`, the same revision as [P1](prototype-p1.md). P1 used Chrome for Testing on Linux arm64 under Xvfb. P2 uses Chromium on macOS in headless mode. The two runs differ in OS, build and input path.

## Build

The four [patches](../../../Desktop/patches/) register resources and two internal URLs, enable the vertical strip by default, put a WebView in the strip and add a second WebView above `MultiContentsView`. The native strip stays attached but hidden. The toolbar, omnibox and page hosts stay in Views. The [sidebar handler](../../../Desktop/src/open/sidebar_ui.cc) projects the owning window's `TabStripServiceView` into buttons. The page sends tab IDs over Mojo. The browser resolves each ID in that window. The [overlay](../../../Desktop/src/open/surfaces.cc) declares one 200 × 200 input region at (300,350).

I copied the P2 inputs from the repository root to the M5. These commands assume a clean pin and a new output directory.

```bash
tar cf - Desktop/{VERSIONS,patches,src/open,webui/prototype,tools/apply-p2.sh} |
  ssh m5 'cd ~/Developer/open-desktop && mkdir p2/run && cd p2/run && tar xf -'
# On the M5
cd ~/Developer/open-desktop/p2/run
bash Desktop/tools/apply-p2.sh ../../src
cd ../../src
cp -c -R out/Stock out/Open
```

GN needed no additional args. The clone inherited `is_debug=false`, `is_component_build=false`, `is_official_build=false`, zero symbol levels, `target_cpu="arm64"`, `chrome_pgo_phase=0`, `use_remoteexec=false`, `use_siso=false` and `fatal_linker_warnings=false`. The M5 wrapper at `~/Developer/open-desktop/p2/run/build.sh` uses the load gate and pressure watchdog from `build-stock.sh`. It adds the native tsrs binary directory to PATH and runs these commands inside the exclusive ticket.

```bash
taskpolicy -b nice -n 10 gn gen out/Open
taskpolicy -b nice -n 10 third_party/ninja/ninja -C out/Open -j 6 chrome
```

I started the wrapper in a separate session and waited for its exit. The logs are on the M5 in `p2/run/build{1,2,3,4}.log`. The first run found eight CSS formatting errors and a dependency check that counted the compiler's own declarations. The second passed both linters and [tsrs](../../../Desktop/webui/prototype/compile.py) 7.1.0-beta.tsrs5, then stopped on `-Wobjc-missing-property-synthesis`. Patch 0004 now explicitly synthesizes the hit region.

```bash
cd ~/Developer/open-desktop/p2/run
OPEN_HEAVY_EXCLUSIVE=1 python3 -c 'import os,subprocess,sys
with open(sys.argv[1],"xb") as log:
 p=subprocess.Popen([os.path.expanduser("~/Library/Caches/OpenRE/scripts/heavy.sh"),"./build.sh"],start_new_session=True,stdin=subprocess.DEVNULL,stdout=log,stderr=subprocess.STDOUT)
 sys.exit(p.wait())' build4.log
# The WebUI build action runs these from out/Open
tsrs --noEmit -p gen/open/webui/tsconfig_build_ts.json
tsrs -p gen/open/webui/tsconfig_build_ts.json
```

**VERIFIED.** The third build finished `[598/598] ACTION //chrome:verify_libraries_chrome_app`, exit 0 at 11:57:23. The first headless run found a hidden 0 × 0 sidebar, even with both names in the DOM. I gave the sidebar a one-row preferred size and removed the bottom controls' unbounded growth in patch 0003. The overlay now overrides focus behavior because WebView reset it on attachment. The incremental rebuild made 38,049 GN targets, finished `[8/8] ACTION //chrome:verify_libraries_chrome_app` and exited 0 at 11:59:33. The inherited linker warning was `ld64.lld: warning: directory not found for option -L/usr/local/lib`. All measurements below use this rebuild. A clean reapplication of the four final patches to files from the pin reproduced all 28 SHA-256 hashes checked against the M5 tree, including the version file and the copied Open sources.

## Reproduce the measurements

The [runner](../../../Desktop/tools/proto-p2/measure.mjs) uses Node 26.12.1. Each invocation launches `out/Open/Chromium.app/Contents/MacOS/Chromium` with a new profile, `--headless --window-size=1200,840 --force-renderer-accessibility=complete --remote-debugging-port=0` and local HTTP pages. See `launch.json` per run for the full argument vector. The tabs and keys runs add `--enable-ui-devtools=0`. Only keys enables Chromium's UI DevTools synthetic events. All inputs go to the disposable browser through its loopback sockets. No OS input or display capture.

```bash
# Repository root
scp -q Desktop/tools/proto-p2/measure.mjs m5:Developer/open-desktop/p2/run/measure.mjs
# On the M5
cd ~/Developer/open-desktop/src
measure_p2() {
  OPEN_HEAVY_EXCLUSIVE=1 ~/Library/Caches/OpenRE/scripts/heavy.sh /opt/homebrew/bin/node \
    ../p2/run/measure.mjs "$1" "../p2/run/final/$2"
}
measure_p2 tabs tabs
measure_p2 drop drop
measure_p2 memory memory
for i in 1 2 3 4 5; do measure_p2 startup startup-$i || exit 1; done
for i in {1..20}; do measure_p2 keys keys-$i || exit 1; done
```

## Sidebar and overlay

`measure_p2 tabs tabs` queried Views with `DOM.getDocument` and `CSS.getMatchedStylesForNode`, then read the sidebar's bounding boxes and computed styles. [Metrics](../../../.re/proto-p2/final/tabs/metrics.json) and [WebView screenshot](../../../.re/proto-p2/final/tabs/sidebar.png) use CSS pixels at DPR 1. The two tabs were Alpha and Beta. Coordinates are relative to the sidebar WebView.

| Metric | [Design system §§1.3–1.4, 2.2–2.3](../spec/design-system.md) | P2 | Verdict |
| --- | --- | --- | --- |
| Expanded Mac sidebar width | 230 | Views strip 240 × 840, WebView 240 × 741, both drawn | FAIL by 10 px |
| Row background and pitch | 36 high, 2 above and below, pitch 40 | (6,2) and (6,42), both 228 × 36 | VERIFIED |
| Horizontal insets | 6 outer, 8 content | 6 on both sides, padding `0px 8px` | VERIFIED |
| Corners | 14, superellipse 1.3 | `14px`, `superellipse(1.3)` | VERIFIED |
| Font | 1.25rem on Mac | 20 px at a 16 px root | VERIFIED ratio. Mac reference size in pixels NOT VERIFIED |
| Dark selected shadow | black 5%, y 0.8, blur 1.5 | `rgba(0, 0, 0, 0.05) 0px 0.8px 1.5px 0px` | VERIFIED |

The selected fill computed to `color(srgb 0.834972 0.865915 0.900295 / 0.1825)`. The prototype uses the system Highlight color. Space themes, icons, close buttons and visual parity are **NOT VERIFIED**. P1 Views rows were 216 × 30 with pitch 32. Webium used horizontal 233 × 34 tabs. P2 matches the specified vertical pitch.

Views reported `Overlay` at (240,46), 960 × 794, drawn, `FocusBehavior=NEVER`. The WebUI loaded the button. **NOT VERIFIED** for pass-through, transparency over a live page, animations or frame timing. A direct CDP click on either WebView selects the recipient in advance. It cannot reproduce P1's window-level hit test. A headless run has no display presentation timestamps suitable for the [architecture thresholds](../ARCHITECTURE.md#3-chrome-ui-decision-7).

## Startup

`measure_p2 startup startup-$i` timed the interval from immediately before process spawn to each observation in order, with a monotonic Node clock. The runner polls every 10 ms. The last observation includes the earlier checks and CDP attachment time. Five fresh profiles reused warm OS caches.

| Elapsed ms | 1 | 2 | 3 | 4 | 5 | Median |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| Browser WebSocket connected | 301.369 | 282.405 | 292.766 | 296.756 | 282.930 | 292.766 |
| Alpha loaded | 377.135 | 321.291 | 328.838 | 373.939 | 322.484 | 328.838 |
| Alpha selected in sidebar | 447.346 | 431.130 | 447.347 | 447.376 | 434.624 | 447.346 |
| Overlay button loaded too | 453.411 | 436.627 | 450.293 | 452.050 | 437.170 | 450.293 |

**VERIFIED** headless readiness. The first launch immediately after relinking (`tabs`, with UI DevTools) took 4018.458 / 4157.690 / 4176.335 / 4179.828 ms. It is outside the five startup runs. **NOT VERIFIED** for cold launch, first presented frame or change from P1. P1 reported tab switching only.

## P1 failures

| Flow | P1 Views | P1 default Webium | P2 headless |
| --- | --- | --- | --- |
| Named tab roles with selected state | PASS 2/2 | FAIL 0/2 | PASS 2/2 in renderer. Platform tree NOT VERIFIED |
| Drop navigates existing Beta, keeps Alpha and two tabs | PASS 20/20 | FAIL 0/20 | PASS 20/20 in sidebar. Native routing NOT VERIFIED |
| Shortcut sends next letter to address field | PASS 20/20 | FAIL 0/20 | NOT VERIFIED. Neither recipient recorded `z` |
| Edit and revert URL within two Escapes | PASS | FAIL | PASS 20/20 after Cmd+L and Backspace |

**Tab selection.** `measure_p2 tabs tabs` clicked the two row centers through `Input.dispatchMouseEvent`. The runner checked the corresponding page's visibility and the active row. `Accessibility.getFullAXTree` returned two named `tab` nodes. Selected bits changed from [Alpha 1, Beta 0](../../../.re/proto-p2/final/tabs/ax-Alpha.json) to [Alpha 0, Beta 1](../../../.re/proto-p2/final/tabs/ax-Beta.json). Opening Extra and middle-clicking its row removed its CDP target and restored two rows. P1 also used a platform accessibility tree. VoiceOver exposure is **NOT VERIFIED**.

**Drop.** `measure_p2 drop drop` used `Input.setInterceptDrags` on Alpha's real link. It transferred the intercepted payload to the sidebar at (120,60) via `Input.dispatchDragEvent` and then released the intercepted source with `dragCancel`. All [20 records](../../../.re/proto-p2/final/drop/drops.json) show a trusted drag start and a trusted drop on Beta with the matching URL. Beta's original target navigated to `/Drop0` through `/Drop19`. Alpha stayed on `/Alpha`. Zero third tabs and zero wrong targets. A separate `text/plain` drop of `about:blank` returned [one rejection](../../../.re/proto-p2/final/drop/errors.json) and left Beta unchanged. The source cancellation means this checks the sidebar handler through navigation, with **NOT VERIFIED** for OS drag completion and window-level choice of destination.

**Focus.** `measure_p2 keys keys-$i` used 20 fresh profiles. Each ran [Ctrl+L](../../../.re/proto-p2/final/keys-1/Ctrl-L.json) then [Cmd+L](../../../.re/proto-p2/final/keys-1/Cmd-L.json) from Alpha. The runner switched away and back, clicked Alpha and required an initial `{0,0}` selection. CDP sent `Input.dispatchKeyEvent` with native key code 37 and modifiers 2 or 4. UI DevTools read `OmniboxViewViews.Text` and `SelectedRange`. It dispatched the next keys to the containing Widget, so the test could not force the omnibox to accept them.

| Observation | Ctrl+L | Cmd+L |
| --- | ---: | ---: |
| Entire 21-character URL selected, range `{21,0}` | 0/20 | 20/20 |
| Field changed to `z` | 0/20 | 0/20 |
| Page recorded `z` keydown | 0/20 | 0/20 |
| Window Backspace cleared the URL | 0/20 | 20/20 |
| Two Escapes restored the URL after deletion | No deletion | 20/20 |

Cmd+L is the Mac address shortcut. Literal Ctrl+L left the field unchanged. In both cases Alpha reported `document.hasFocus() == true` and a trusted `l` keydown in 20/20 trials. This alone cannot establish where the next character goes. [Widget dispatch](https://github.com/chromium/chromium/blob/160.0.8195.19/components/ui_devtools/views/widget_element.cc#L113-L117) sends a key event directly. [View dispatch](https://github.com/chromium/chromium/blob/160.0.8195.19/components/ui_devtools/views/view_element.cc#L224-L241) bypasses the input method and inserts characters only when the caller selects a text field. Targeting the field would invalidate this test. The window edit is **VERIFIED**. Lost keystrokes, unique native focus and F6 cycling are **NOT VERIFIED**.

## UI memory

`measure_p2 memory memory` started Alpha and Beta and added two Alpha windows with `Target.createTarget({newWindow:true,...})`. `Browser.getWindowForTarget` confirmed distinct windows. Each WebUI target emitted a unique `performance.mark` under `Tracing.start` with `blink.user_timing`. Every mark resolved to exactly one renderer PID in `SystemInfo.getProcessInfo`. The runner also found the shared `--top-chrome-webui` renderer via `ps -o command= -p PID`. It measured each distinct process using `ps -o rss= -p PID`, three times with 200 ms between samples. The browser is separate. Page and GPU processes are excluded.

| Windows | Component and PIDs | RSS samples in KiB | Median MiB |
| --- | --- | --- | ---: |
| [1](../../../.re/proto-p2/final/memory/memory-1.json) | Sidebar 70778 | 181824, 181824, 181824 | 177.56 |
| 1 | Overlay 70779 | 173072, 173072, 173072 | 169.02 |
| 1 | Shared top chrome 70781 | 220480, 220480, 220480 | 215.31 |
| 1 | All UI renderers | 575376, 575376, 575376 | 561.89 |
| 1 | Browser | 289360, 289360, 289360 | 282.58 |
| [3](../../../.re/proto-p2/final/memory/memory-3.json) | Sidebars 70778, 70851, 70854 | 540320, 540352, 540352 | 527.69 |
| 3 | Overlays 70779, 70786, 70853 | 516896, 516896, 516896 | 504.78 |
| 3 | Shared top chrome 70781 | 270656, 270656, 270656 | 264.31 |
| 3 | All UI renderers | 1327872, 1327904, 1327904 | 1296.78 |
| 3 | Browser | 320176, 322336, 320400 | 312.89 |

| UI renderer totals | 1 window | 3 windows |
| --- | ---: | ---: |
| [P1 Views](prototype-p1.md#renderer-memory), Linux PSS | 1 PID, 56.12 MiB | 1 PID, 84.27 MiB |
| P1 Webium, Linux PSS | 1 PID, 61.93 MiB | 3 PIDs, 141.98 MiB |
| P2 hybrid, macOS RSS | 3 PIDs, 561.89 MiB | 7 PIDs, 1296.78 MiB |

**VERIFIED** process counts and RSS. Summing resident set size counts shared pages in every process. Linux proportional set size apportions them. macOS lacks the P1 `/proc/PID/smaps_rollup` measurement. P2 PSS, the [tentative 60/100 MB budgets](architecture-opus.md#2-day-prototype-plan) and memory deltas versus P1 are **NOT VERIFIED**. The P2 sidebar and overlay alone used two and six processes, with summed median RSS of 346.58 and 1032.47 MiB. This is a reason to measure an on-demand overlay before committing to a permanent one. The experiment cannot isolate the native toolbar's cost or predict the cost of adding a toolbar to an existing WebUI.

All 28 reported browser launches exited 0. [Chromium stderr](../../../.re/proto-p2/final/tabs/chrome.log) included an unrecognized V8 flag (`--scavenger_direct_old_allocation`) and a quarantine-attribute removal error. Their effect on startup is **NOT VERIFIED**. The [local evidence](../../../.re/proto-p2/final/) is ignored by Git. The commands regenerate the same file layout on the M5. Renderer crash recovery and real-display performance are **NOT VERIFIED**.
