# P1 · Views and Webium in Chrome for Testing 160

Linux arm64 VM, 2026-12-14. Decision 7 in [Architecture §3](../ARCHITECTURE.md#3-chrome-ui-decision-7) remains **INCONCLUSIVE**. This run covers the stock control and the upstream Webium shell. P2 still needs to test the hybrid with native page hosts and a separate overlay, then measure presentation on a real display.

## Build and variant proof

The [known-good download list](https://googlechromelabs.github.io/chrome-for-testing/known-good-versions-with-downloads.json) had linux-arm64 Chrome builds 160.0.8195.{0,4,7,19}. I used [160.0.8195.19](https://storage.googleapis.com/chrome-for-testing-public/160.0.8195.19/linux-arm64/chrome-linux-arm64.zip). The ZIP SHA-256 was `ec3473850f295bdb38f8452a9e98d2e0ec270f2344791545d8e3ad9228248b30`. The ELF header identified AArch64. CDP reported Chrome/160.0.8195.19 at `5a8465c2f0d8a642643ed08b19b7070c354b5cad`.

Each launch used a new profile, private Xvfb (1280 × 900, 24-bit), private D-Bus session and AT-SPI registry. The window was 1200 × 840 at 1×. Alpha and Beta were loopback pages with distinct titles and solid backgrounds. The script checked the UI in each run before measuring. The Views setting uses [the tagged preference names](https://github.com/chromium/chromium/blob/160.0.8195.19/chrome/common/pref_names.h#L1135-L1149). Coordinates are screen pixels from the top left.

| Run | Setting | Screenshot and independent proof | Verdict |
| --- | --- | --- | --- |
| A | `vertical_tabs.enabled=true`, `collapsed_state=false` under `vertical_tabs` | [Views](../../../.re/proto-p1/final/A/flows/initial.png) · [AT-SPI](../../../.re/proto-p1/final/A/flows/native.json) shows Alpha and Beta at (12,55) and (12,87), both 216 × 30. No Webium target. | VERIFIED |
| B | `--enable-features=Webium` | [Shell](../../../.re/proto-p1/final/B/flows/initial.png) · [DOM](../../../.re/proto-p1/final/B/flows/dom.json) has two horizontal tabs and two `embed` elements of type `application/x-chromium-surface-embed`. | VERIFIED |
| Bplus | `--enable-features=Webium,SurfaceEmbed` | [Shell](../../../.re/proto-p1/final/Bplus/flows/initial.png) · [DOM](../../../.re/proto-p1/final/Bplus/flows/dom.json) has the same two embeds. This repeats B. | VERIFIED |
| Bguest | `--enable-features=Webium --disable-features=SurfaceEmbed` | [Shell](../../../.re/proto-p1/final/Bguest/flows/initial.png) · [DOM](../../../.re/proto-p1/final/Bguest/flows/dom.json) has two iframes. I added this control to isolate embedding behavior. | VERIFIED |

All three Webium runs had a CDP `browser_ui` target at `chrome://webui-browser/`. Its `webui-browser-tab` elements were at (12,7) and (245,7), both 233 × 34. [SurfaceEmbed defaults on](https://github.com/chromium/chromium/blob/160.0.8195.19/components/surface_embed/common/features.cc#L11-L13). The [controller](https://github.com/chromium/chromium/blob/160.0.8195.19/chrome/browser/ui/webui_browser/webui_browser_ui.cc#L137-L145) passes this flag to the [element template](https://github.com/chromium/chromium/blob/160.0.8195.19/chrome/browser/resources/webui_browser/webview.html.ts#L9-L19).

## Functional results

**Use a Views address field as the P2 control and keep browser shortcuts in C++.** In default Webium, after Ctrl-L the address field appeared selected but the page received the next letter on 20/20 trials. This is a reason to test the focus boundary explicitly in P2. The overlay result supports testing a WebUI layer above content.

| Flow | A | B | Bplus | Bguest |
| --- | --- | --- | --- | --- |
| Browser activation, correct page | VERIFIED 200/200 | VERIFIED 200/200 | VERIFIED 200/200 | VERIFIED 200/200 |
| Link reaches tab area and opens | VERIFIED 20/20 | VERIFIED 20/20 | VERIFIED 20/20 | VERIFIED 20/20 |
| Drop navigates the intended existing tab | VERIFIED 20/20 | NOT VERIFIED 0/20 | NOT VERIFIED 0/20 | NOT VERIFIED 0/20 |
| F6 reaches tab UI and cycles back | VERIFIED 4 presses | NOT VERIFIED 0/4 left page | NOT VERIFIED 0/4 left page | NOT VERIFIED 0/4 left page |
| Ctrl-L sends next letter to address field | VERIFIED 20/20 | NOT VERIFIED 0/20 | NOT VERIFIED 0/20 | VERIFIED 20/20 |
| Esc restores original URL within two presses after edit | VERIFIED | NOT VERIFIED | NOT VERIFIED | NOT VERIFIED |
| Ctrl-2 from a focused tab control selects Beta | VERIFIED 1/1 | VERIFIED 1/1 | VERIFIED 1/1 | VERIFIED 1/1 |
| Named tab roles with selected state | VERIFIED 2/2 | NOT VERIFIED 0/2 | NOT VERIFIED 0/2 | NOT VERIFIED 0/2 |
| Overlay receives inside hits, page receives outside hits | Outside A scope | VERIFIED 20/20 each | VERIFIED 20/20 each | VERIFIED 20/20 each |

**Drag.** I dragged Alpha's real anchor to the center of Beta. AT-SPI supplied the link and Views row bounds. The Webium DOM supplied the shell row bounds. A went from (345,262) to (120,102). B variants went from (105,250) to (361,24). Each drag produced a trusted start and a trusted end with copy effect. CDP target IDs distinguished [a navigation in Beta](../../../.re/proto-p1/final/A/flows/drag.json) from [a new third tab](../../../.re/proto-p1/final/B/flows/drag.json). All Webium runs kept Beta unchanged. A, B and Bplus restored the original tabs between trials. For Bguest I used a fresh profile per drop. Two earlier attempts to reuse a guest window failed after its first drop. The Alpha pixel was absent 350 ms after reset in one. In the other, CDP disconnected after closing the third tab. A separate exploratory run also lost CDP while opening windows after switching. The cause is **INCONCLUSIVE**. The reported PSS runs used fresh launches for all variants.

**Focus.** A's [F6 sequence](../../../.re/proto-p1/final/A/flows/focus.json) went from Alpha to the address entry, Alpha row, CfT banner link and back to the page. After typing `z`, the first Escape closed the popup. The second restored the URL and kept the entry focused. AT-SPI sometimes still marked the page document focused alongside a control. I used page `document.hasFocus()`, field values and trusted key events to disambiguate. Unique platform focus remains **INCONCLUSIVE**.

In B and Bplus, [the shell focus path](../../../.re/proto-p1/final/B/flows/focus.json) ended at `input#input` after Ctrl-L. The page retained keyboard focus and [received 20 letters and 40 Escape keydowns](../../../.re/proto-p1/final/B/flows/edits.json) in 20 repetitions from a page click. In Bguest the field received the letter, but was empty after two Escapes in the detailed cycle. In each shell, clicking the address field directly and typing worked. Six Shift-Tab presses from that control reached Beta's close button. AT-SPI reported an unnamed push button, the shell identified the tab descendant, and Alpha no longer had focus. Ctrl-2 then selected Beta. In A, F6 twice put focus on Alpha's row for this shortcut.

**Accessibility.** A's [second native tree](../../../.re/proto-p1/final/A/flows/beta-native.json) flipped the two `page tab` selected bits from (1,0) to (0,1). B showed unnamed sections with static Alpha and Beta text. [CDP Accessibility.getFullAXTree](../../../.re/proto-p1/final/B/flows/shell.json) also had zero tab roles. Each page had a separate web document. The B and Bplus platform trees still listed Alpha alongside Beta after the switch. The guest tree listed only Beta under the shell.

**Overlay.** I injected a fixed, transparent, pointer-inert layer into the Webium target with one pointer-active 200 × 200 child at (300,350). The [screenshot](../../../.re/proto-p1/final/B/flows/overlay.png) and [trusted click log](../../../.re/proto-p1/final/B/flows/overlay.json) agree. At x=350 the solid child was `#be3264`. At x=650 the page was `#50a5ea`. Alternating clicks at y=400…495 in 5 px steps hit only the expected recipient. The page recorded y=309…404, consistent with its 91 px top offset. Each run had zero resize events and a 1200 × 749 viewport before and after. This verifies static hit testing inside one shell. Animated Compact Mode and a separately hosted transparent WebView remain **INCONCLUSIVE**.

## Activation and presentation

**INFO only.** Each run alternated the two pages via browser CDP `Target.activateTarget`. After 20 warmups, the script made 200 calls, waited for the expected pixel at (800,500) and paused 75 ms before the next call. The page colors were `#50a5ea` and `#e69b54`. An X root read includes polling and confirms visible content. It cannot give a scanout time or prove that the tab highlight appeared in the same frame.

| Run | Correct pixels | Call → X pixel, ms p50 / p95 / p99 | Call → Chrome presentation, ms p50 / p95 / p99 | Real-display timing |
| --- | ---: | --- | --- | --- |
| A | 200/200 | 9.228 / 21.507 / 23.462 | 7.962 / 20.263 / 22.769 (200 successes) | INCONCLUSIVE |
| B | 200/200 | 23.732 / 40.205 / 41.727 | 0 presentation records | INCONCLUSIVE |
| Bplus | 200/200 | 23.887 / 39.407 / 41.998 | 0 presentation records | INCONCLUSIVE |
| Bguest | 200/200 | 22.927 / 31.871 / 38.265 | 0 presentation records | INCONCLUSIVE |

The [Chromium reporter](https://github.com/chromium/chromium/blob/160.0.8195.19/third_party/blink/common/page/content_to_visible_time_reporter.cc#L81-L131) emits `TabSwitching::Latency` in category `latency` and [records successful presentation separately](https://github.com/chromium/chromium/blob/160.0.8195.19/third_party/blink/common/page/content_to_visible_time_reporter.cc#L169-L210). The analysis pairs begin/end by PID and trace ID, assigns each begin to its enclosing Linux monotonic call interval, and accepts only a single `RESULT_SUCCESS`. A's internal begin → end was 7.592 / 19.176 / 21.488 ms. The call column starts immediately before the CDP send. All percentiles use nearest rank. No Webium trace contained this event. CDP also returned no `Browser.Tabs.TabSwitchResult3` histogram for Webium. No timing comparison qualifies for a decision.

## Renderer memory

Fresh launches separate from the switch runs. PSS is proportional set size. The first window had two tabs. CDP created two more normal windows with one Alpha each. `Browser.getWindowForTarget` confirmed distinct window IDs. For Webium, a unique `performance.mark` in each shell gave the host PID in a `blink.user_timing` trace. Each matched a renderer in `SystemInfo.getProcessInfo`. I summed the `Pss:` field of each distinct PID's `/proc/PID/smaps_rollup` three times, 200 ms apart. The last column gives the median in MiB.

| Run | Windows | UI PIDs | Total PSS samples, KiB | MiB | Measurement |
| --- | ---: | --- | --- | ---: | --- |
| A | 1 | 431111 | 57464, 57463, 57463 | 56.12 | VERIFIED |
| A | 3 | 431111 | 86296, 86296, 86296 | 84.27 | VERIFIED |
| B | 1 | 431467 | 63420, 63420, 63420 | 61.93 | VERIFIED |
| B | 3 | 431467, 431563, 432000 | 145389, 145389, 145396 | 141.98 | VERIFIED |
| Bplus | 1 | 432722 | 60644, 60643, 60643 | 59.22 | VERIFIED |
| Bplus | 3 | 432722, 432810, 432860 | 143268, 143258, 143239 | 139.90 | VERIFIED |
| Bguest | 1 | 433713 | 61101, 61100, 61100 | 59.67 | VERIFIED |
| Bguest | 3 | 433713, 433833, 434564 | 143706, 143706, 143713 | 140.34 | VERIFIED |

**A has no dedicated tab-strip renderer.** Its numbers cover the one renderer launched with `--top-chrome-webui`, shared across the window count change. Views draws the rows in the browser process. The cost of those rows alone is **INCONCLUSIVE**. B had one shell renderer per window and no additional renderer with that switch. These totals exclude the browser, GPU and page processes. Subtracting A from B would omit the native UI cost. All three Webium totals at three windows exceed the tentative 100 MB reference in [Opus row 8](architecture-opus.md#2-day-prototype-plan). P1 did not measure the proposed hybrid shell plus overlay.

## What the tagged source supports

These are source findings at 160.0.8195.19. A stub in one C++ entry point does not rule out another path in JavaScript.

| Area | Present | Limits |
| --- | --- | --- |
| Window | [Webium defaults off](https://github.com/chromium/chromium/blob/160.0.8195.19/chrome/common/chrome_features.cc#L2020). The [factory](https://github.com/chromium/chromium/blob/160.0.8195.19/chrome/browser/ui/views/frame/browser_window_factory.cc#L31-L39) checks the [feature](https://github.com/chromium/chromium/blob/160.0.8195.19/chrome/browser/ui/webui_browser/webui_browser.cc#L17-L19). A [Views widget and WebView](https://github.com/chromium/chromium/blob/160.0.8195.19/chrome/browser/ui/webui_browser/webui_browser_window.cc#L150-L202) host the shell, with an extensions container and modal dialog host. | The factory selects this path for normal windows only. The [shell template](https://github.com/chromium/chromium/blob/160.0.8195.19/chrome/browser/resources/webui_browser/app.html.ts#L11-L84) places its strip in the title bar and includes a search box, navigation, bookmark and extension controls, content region and side panel. It has no Open sidebar or Compact Mode layer. |
| Tabs | [Mojo bindings](https://github.com/chromium/chromium/blob/160.0.8195.19/chrome/browser/ui/webui_browser/webui_browser_ui.cc#L228-L262) connect guest contents, tab strip and drag services. The strip [reads a snapshot and observes changes](https://github.com/chromium/chromium/blob/160.0.8195.19/chrome/browser/resources/webui_browser/tab_strip/tab_strip.ts#L117-L154) and [requests activation and close](https://github.com/chromium/chromium/blob/160.0.8195.19/chrome/browser/resources/webui_browser/tab_strip/tab_strip.ts#L333-L346). | The [row template](https://github.com/chromium/chromium/blob/160.0.8195.19/chrome/browser/resources/webui_browser/tab_strip/tab.html.ts#L9-L24) renders a title, close button and active corners. The [row class](https://github.com/chromium/chromium/blob/160.0.8195.19/chrome/browser/resources/webui_browser/tab_strip/tab.ts#L91-L120) reflects visual state. Neither supplies the tab semantics missing in the tree. The strip marks assigning a tab to a group as unfinished. |
| Drag | The [drop callback](https://github.com/chromium/chromium/blob/160.0.8195.19/chrome/browser/resources/webui_browser/tab_strip/tab_strip.ts#L480-L509) takes tab node IDs and a point. | The window's [drag update, exit and end hooks](https://github.com/chromium/chromium/blob/160.0.8195.19/chrome/browser/ui/webui_browser/webui_browser_window.cc#L1017-L1032) are stubs. A tab drag and a page URL drop use different data. P1 did not isolate the cause of wrong targeting. |
| Address and keys | [RealboxHandler](https://github.com/chromium/chromium/blob/160.0.8195.19/chrome/browser/ui/webui_browser/webui_browser_ui.cc#L194-L211) backs the search box. [Focus and selection](https://github.com/chromium/chromium/blob/160.0.8195.19/chrome/browser/resources/webui_browser/app.ts#L336-L348) and [browser accelerator dispatch](https://github.com/chromium/chromium/blob/160.0.8195.19/chrome/browser/ui/webui_browser/webui_browser_window.cc#L1065-L1093) exist. | [WebUIStubLocationBar](https://github.com/chromium/chromium/blob/160.0.8195.19/chrome/browser/ui/webui_browser/webui_stub_location_bar.cc#L45-L88) leaves focus, revert, save and omnibox accessors unfinished. [Tab focus restoration and URL formatting](https://github.com/chromium/chromium/blob/160.0.8195.19/chrome/browser/resources/webui_browser/app.ts#L262-L288) have TODOs. Secondary FocusManager shortcuts are pending and the non-Mac keyboard fallback returns false. |
| Other browser UI | [Bookmark, extension and side panel handlers](https://github.com/chromium/chromium/blob/160.0.8195.19/chrome/browser/ui/webui_browser/webui_browser_ui.cc#L280-L335) exist. | [Toolbar security updates, toolbar/menu focus and visibility](https://github.com/chromium/chromium/blob/160.0.8195.19/chrome/browser/ui/webui_browser/webui_browser_window.cc#L882-L941) and [download bubble access, pending-download close confirmation and ShowAppMenu](https://github.com/chromium/chromium/blob/160.0.8195.19/chrome/browser/ui/webui_browser/webui_browser_window.cc#L983-L1019) contain stubs. P1 made no end-to-end claim for these surfaces. |

## Reproduce

Run from the repository root on this Ubuntu 24.04 arm64 VM with Xvfb, Python 3, python3-dbus, dbus-daemon, uv, curl and dpkg-deb. The [launcher](../../../Desktop/tools/proto-p1/collect.sh) pins the measured download and obtains temporary dependencies without a system install. The browser cache is `~/.cache/open-desktop/cft/160.0.8195.19/`. Use a separate `OUT` for another run to preserve the original evidence.

```bash
curl -fsSL https://googlechromelabs.github.io/chrome-for-testing/known-good-versions-with-downloads.json |
  python3 -c 'import json,sys
for v in json.load(sys.stdin)["versions"]:
 if v["version"].startswith(("160.0.8195.","159.0.8154.")):
  for d in v["downloads"]["chrome"]:
   if d["platform"]=="linux-arm64": print(v["version"], d["url"])'
bash Desktop/tools/proto-p1/collect.sh A B Bplus Bguest
python3 Desktop/tools/proto-p1/results.py
```

[run.py](../../../Desktop/tools/proto-p1/run.py) launches a private display with `Xvfb -displayfd 1 -screen 0 1280x900x24 -nolisten tcp -noreset`, enables AT-SPI and starts Chrome with `--ozone-platform=x11 --force-renderer-accessibility=complete --remote-debugging-port=0`. [measure.py](../../../Desktop/tools/proto-p1/measure.py) uses browser CDP and XTEST only on that new display. A page CDP input target cannot exercise a Views drop or the full browser focus path. No extension debugger or physical input was used. [results.py](../../../Desktop/tools/proto-p1/results.py) reads existing measurements.

The screenshot and tree links above point to local, ignored evidence. The commands regenerate them in `.re/proto-p1/final/<run>/`. Each of `pss/`, `switch/` and `flows/` has its own launch log, screenshot, CDP target list and native and renderer trees. The raw timing data are in `switch/times.json` and `switch/switches.json.gz`. Memory samples and PID traces are in `pss/memory-{1,3}.json` and `pss/pss-{1,3}.json.gz`. The functional records are `flows/{focus,edits,drag,overlay}.json` with overlay only on Webium. Bguest stores drops 2–20 in separate `flows/drop-NN/` directories. To rerun one part, use `MODES=flows OUT=.re/proto-p1/repeat bash Desktop/tools/proto-p1/collect.sh B`.
